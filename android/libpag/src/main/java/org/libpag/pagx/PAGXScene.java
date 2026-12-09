package org.libpag.pagx;

import android.content.res.AssetManager;

import org.extra.tools.LibraryLoadUtils;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * A loaded PAGX document ready for rendering. A scene owns the runtime state of the document:
 * ViewModel values, animations, and the layers with interaction roles. Loading happens on the
 * calling thread; from then on every access goes through the process-wide render thread, so a scene
 * can be created on a background thread and handed to a {@link PAGXRenderTarget}.
 */
public final class PAGXScene {
    static {
        LibraryLoadUtils.loadLibrary("pag");
    }

    private static final int BYTE_CACHE_LIMIT = 8 * 1024 * 1024;
    private static final int READ_BUFFER_SIZE = 64 * 1024;
    // Keyed by the asset path, in least recently used order. The bytes are shared by every scene
    // loaded from the same asset, so rebuilding a view does not read the file again.
    private static final LinkedHashMap<String, byte[]> byteCache =
        new LinkedHashMap<String, byte[]>(16, 0.75f, true);
    private static int cachedBytes = 0;
    private static int assetReads = 0;

    private final float sceneWidth;
    private final float sceneHeight;
    private final PAGXViewModel sceneViewModel;
    private long nativeContext;

    private PAGXScene(long nativeContext, float width, float height, long viewModelContext,
                      String[] propertyNames, int[] propertyTypes) {
        this.nativeContext = nativeContext;
        this.sceneWidth = width;
        this.sceneHeight = height;
        this.sceneViewModel = viewModelContext == 0 ? null :
            new PAGXViewModel(viewModelContext, propertyNames, propertyTypes);
    }

    /**
     * Loads a document from an asset of the app. The content may be a PAG v4 binary or PAGX XML.
     * The bytes are kept in a process-wide cache, so loading the same asset again does not read
     * the file. Returns null if the asset cannot be read or parsed.
     */
    public static PAGXScene loadAsset(AssetManager assets, String path) {
        if (assets == null || path == null) {
            return null;
        }
        byte[] bytes = readAssetBytes(assets, path);
        if (bytes == null) {
            return null;
        }
        return create(nativeLoadBytes(bytes));
    }

    private static byte[] readAssetBytes(AssetManager assets, String path) {
        synchronized (byteCache) {
            byte[] cached = byteCache.get(path);
            if (cached != null) {
                return cached;
            }
        }
        byte[] bytes = null;
        InputStream stream = null;
        try {
            stream = assets.open(path);
            ByteArrayOutputStream output = new ByteArrayOutputStream();
            byte[] buffer = new byte[READ_BUFFER_SIZE];
            int read;
            while ((read = stream.read(buffer)) > 0) {
                output.write(buffer, 0, read);
            }
            bytes = output.toByteArray();
        } catch (IOException e) {
            return null;
        } finally {
            if (stream != null) {
                try {
                    stream.close();
                } catch (IOException ignored) {
                    // The bytes are already read, so a failed close changes nothing.
                }
            }
        }
        synchronized (byteCache) {
            assetReads++;
            if (bytes.length <= BYTE_CACHE_LIMIT) {
                byteCache.put(path, bytes);
                cachedBytes += bytes.length;
                Iterator<Map.Entry<String, byte[]>> entries = byteCache.entrySet().iterator();
                while (cachedBytes > BYTE_CACHE_LIMIT && entries.hasNext()) {
                    Map.Entry<String, byte[]> eldest = entries.next();
                    cachedBytes -= eldest.getValue().length;
                    entries.remove();
                }
            }
        }
        return bytes;
    }

    /**
     * Returns how many times asset bytes were read from a file since the process started, for
     * diagnostics and integration tests.
     */
    static int assetReadCount() {
        synchronized (byteCache) {
            return assetReads;
        }
    }

    /**
     * Loads a document from memory. The content may be a PAG v4 binary or PAGX XML. Returns null if
     * the bytes cannot be parsed.
     */
    public static PAGXScene loadBytes(byte[] data) {
        if (data == null) {
            return null;
        }
        return create(nativeLoadBytes(data));
    }

    /**
     * Loads a document from a file. The content may be a PAG v4 binary or PAGX XML. Returns null if
     * the file cannot be read or parsed.
     */
    public static PAGXScene loadFile(String path) {
        if (path == null) {
            return null;
        }
        return create(nativeLoadFile(path));
    }

    private static PAGXScene create(long handle) {
        if (handle == 0) {
            return null;
        }
        long viewModelHandle = nativeViewModel(handle);
        String[] names = viewModelHandle != 0 ? nativePropertyNames(viewModelHandle) : null;
        int[] types = viewModelHandle != 0 ? nativePropertyTypes(viewModelHandle) : null;
        return new PAGXScene(handle, nativeWidth(handle), nativeHeight(handle), viewModelHandle,
            names, types);
    }

    /**
     * Returns the document canvas width.
     */
    public float width() {
        return sceneWidth;
    }

    /**
     * Returns the document canvas height.
     */
    public float height() {
        return sceneHeight;
    }

    /**
     * Returns the root ViewModel of this scene, or null if the document declares none.
     */
    public PAGXViewModel viewModel() {
        return sceneViewModel;
    }

    /**
     * Returns the layers with the given role, in drawing order. The result reflects the document
     * at the time of the call.
     */
    public List<PAGXRoleLayer> layersByRole(final int role) {
        final long handle = nativeContext;
        if (handle == 0) {
            return new ArrayList<>();
        }
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeLayersByRole(handle, role);
            }
        });
        if (!(result instanceof Object[])) {
            return new ArrayList<>();
        }
        Object[] array = (Object[]) result;
        ArrayList<PAGXRoleLayer> layers = new ArrayList<>(array.length);
        for (Object item : array) {
            if (item instanceof PAGXRoleLayer) {
                layers.add((PAGXRoleLayer) item);
            }
        }
        return layers;
    }

    /**
     * Returns the fonts the document needs that the process-wide registry does not resolve, as
     * pairs of family and style. Empty when every requirement is registered.
     */
    String[] missingFonts() {
        final long handle = nativeContext;
        if (handle == 0) {
            return new String[0];
        }
        String[] fonts = nativeMissingFonts(handle);
        return fonts != null ? fonts : new String[0];
    }

    /**
     * Releases the native scene early. Render targets that still reference the scene keep it alive;
     * calls made after release return empty results.
     */
    public void release() {
        final long handle = nativeContext;
        nativeContext = 0;
        if (handle == 0) {
            return;
        }
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeRelease(handle);
            }
        });
    }

    long nativeHandle() {
        return nativeContext;
    }

    private static native long nativeLoadBytes(byte[] data);

    private static native long nativeLoadFile(String path);

    private static native long nativeViewModel(long nativeContext);

    private static native String[] nativePropertyNames(long viewModelContext);

    private static native int[] nativePropertyTypes(long viewModelContext);

    private static native float nativeWidth(long nativeContext);

    private static native float nativeHeight(long nativeContext);

    private static native Object[] nativeLayersByRole(long nativeContext, int role);

    private static native String[] nativeMissingFonts(long nativeContext);

    private static native void nativeRelease(long nativeContext);
}
