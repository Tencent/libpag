package org.libpag.pagx;

import android.content.res.AssetManager;

import org.extra.tools.LibraryLoadUtils;

import java.util.ArrayList;
import java.util.List;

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
     * Returns null if the asset cannot be read or parsed.
     */
    public static PAGXScene loadAsset(AssetManager assets, String path) {
        if (assets == null || path == null) {
            return null;
        }
        return create(nativeLoadAsset(assets, path));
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

    private static native long nativeLoadAsset(AssetManager assets, String path);

    private static native long nativeLoadBytes(byte[] data);

    private static native long nativeLoadFile(String path);

    private static native long nativeViewModel(long nativeContext);

    private static native String[] nativePropertyNames(long viewModelContext);

    private static native int[] nativePropertyTypes(long viewModelContext);

    private static native float nativeWidth(long nativeContext);

    private static native float nativeHeight(long nativeContext);

    private static native Object[] nativeLayersByRole(long nativeContext, int role);

    private static native void nativeRelease(long nativeContext);
}
