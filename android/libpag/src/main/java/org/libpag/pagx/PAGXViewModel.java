package org.libpag.pagx;

import androidx.annotation.ColorInt;

import org.extra.tools.LibraryLoadUtils;

import java.util.HashMap;

/**
 * Provides typed, name-based access to the ViewModel properties of a PAGX scene. Values set here
 * are recorded immediately and applied on the render thread at the next frame; the return value of
 * a setter only reports whether the scene has a property of that name and type.
 */
public final class PAGXViewModel {
    static {
        LibraryLoadUtils.loadLibrary("pag");
    }

    public static final int TYPE_STRING = 1;
    public static final int TYPE_NUMBER = 2;
    public static final int TYPE_BOOLEAN = 3;
    public static final int TYPE_COLOR = 4;
    public static final int TYPE_IMAGE = 5;
    public static final int TYPE_TRIGGER = 6;

    private long nativeContext;
    private final String[] names;
    private final HashMap<String, Integer> types = new HashMap<>();

    PAGXViewModel(long nativeContext, String[] names, int[] types) {
        this.nativeContext = nativeContext;
        this.names = names != null ? names : new String[0];
        if (types != null) {
            for (int i = 0; i < this.names.length && i < types.length; i++) {
                this.types.put(this.names[i], types[i]);
            }
        }
    }

    /**
     * Sets a string property. Passing null restores the value declared by the document.
     */
    public boolean setString(String name, String value) {
        if (!hasType(name, TYPE_STRING)) {
            return false;
        }
        final long handle = nativeContext;
        final String property = name;
        final String data = value;
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetString(handle, property, data);
                PAGXRenderThread.requestFrame();
            }
        });
        return true;
    }

    /**
     * Sets a number property.
     */
    public boolean setNumber(String name, double value) {
        if (!hasType(name, TYPE_NUMBER)) {
            return false;
        }
        final long handle = nativeContext;
        final String property = name;
        final double data = value;
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetNumber(handle, property, data);
                PAGXRenderThread.requestFrame();
            }
        });
        return true;
    }

    /**
     * Sets a boolean property.
     */
    public boolean setBoolean(String name, boolean value) {
        if (!hasType(name, TYPE_BOOLEAN)) {
            return false;
        }
        final long handle = nativeContext;
        final String property = name;
        final boolean data = value;
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetBoolean(handle, property, data);
                PAGXRenderThread.requestFrame();
            }
        });
        return true;
    }

    /**
     * Sets a color property from an ARGB color integer.
     */
    public boolean setColor(String name, @ColorInt int argb) {
        if (!hasType(name, TYPE_COLOR)) {
            return false;
        }
        final long handle = nativeContext;
        final String property = name;
        final int data = argb;
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetColor(handle, property, data);
                PAGXRenderThread.requestFrame();
            }
        });
        return true;
    }

    /**
     * Sets an image property. Passing null restores the image declared by the document.
     */
    public boolean setImage(String name, PAGXImage image) {
        if (!hasType(name, TYPE_IMAGE)) {
            return false;
        }
        final long handle = nativeContext;
        final String property = name;
        final long imageHandle = image != null ? image.nativeHandle() : 0;
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeSetImage(handle, property, imageHandle);
                PAGXRenderThread.requestFrame();
            }
        });
        return true;
    }

    /**
     * Restores the value declared by the document for the named property of any type.
     */
    public boolean reset(String name) {
        if (name == null || !types.containsKey(name)) {
            return false;
        }
        final long handle = nativeContext;
        final String property = name;
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeReset(handle, property);
                PAGXRenderThread.requestFrame();
            }
        });
        return true;
    }

    /**
     * Fires a trigger property, notifying state machines and animations bound to it.
     */
    public boolean fireTrigger(String name) {
        if (!hasType(name, TYPE_TRIGGER)) {
            return false;
        }
        final long handle = nativeContext;
        final String property = name;
        PAGXRenderThread.post(new Runnable() {
            @Override
            public void run() {
                nativeFireTrigger(handle, property);
                PAGXRenderThread.requestFrame();
            }
        });
        return true;
    }

    /**
     * Returns the current value of a string property, or null if the property does not exist or is
     * not a string. The value is read on the render thread, so it reflects the values written
     * before this call.
     */
    public String getString(String name) {
        if (!hasType(name, TYPE_STRING)) {
            return null;
        }
        final long handle = nativeContext;
        final String property = name;
        Object result = PAGXRenderThread.postAndWaitQuery(new PAGXRenderThread.Task() {
            @Override
            public Object run() {
                return nativeGetString(handle, property);
            }
        });
        return result instanceof String ? (String) result : null;
    }

    /**
     * Returns the names of all properties declared by the document, in declaration order.
     */
    public String[] propertyNames() {
        return names.clone();
    }

    /**
     * Returns the type of the named property, or 0 if the property does not exist or its type is
     * not one of the TYPE_* constants.
     */
    public int propertyType(String name) {
        Integer type = types.get(name);
        return type != null ? type : 0;
    }

    private boolean hasType(String name, int type) {
        Integer current = name != null ? types.get(name) : null;
        return current != null && current == type;
    }

    @Override
    protected void finalize() throws Throwable {
        try {
            long handle = nativeContext;
            nativeContext = 0;
            if (handle != 0) {
                nativeRelease(handle);
            }
        } finally {
            super.finalize();
        }
    }

    private static native void nativeSetString(long nativeContext, String name, String value);

    private static native String nativeGetString(long nativeContext, String name);

    private static native void nativeSetNumber(long nativeContext, String name, double value);

    private static native void nativeSetBoolean(long nativeContext, String name, boolean value);

    private static native void nativeSetColor(long nativeContext, String name, int argb);

    private static native void nativeSetImage(long nativeContext, String name, long imageContext);

    private static native void nativeReset(long nativeContext, String name);

    private static native void nativeFireTrigger(long nativeContext, String name);

    private static native void nativeRelease(long nativeContext);
}
