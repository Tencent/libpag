package org.libpag.pagx;

import org.extra.tools.LibraryLoadUtils;

/**
 * A layer with an interaction role in a PAGX scene: a slot that host content can replace, or a
 * hotspot that receives taps. Handles are obtained from {@link PAGXScene#layersByRole(int)}.
 */
public final class PAGXRoleLayer {
    static {
        LibraryLoadUtils.loadLibrary("pag");
    }

    /**
     * A slot layer whose content the host app replaces.
     */
    public static final int SLOT = 1;
    /**
     * A hotspot layer that receives taps.
     */
    public static final int HOTSPOT = 2;

    private final String layerId;
    private final int layerRole;
    private long nativeContext = 0;

    PAGXRoleLayer(long nativeContext, String layerId, int layerRole) {
        this.nativeContext = nativeContext;
        this.layerId = layerId;
        this.layerRole = layerRole;
    }

    public String id() {
        return layerId;
    }

    public int role() {
        return layerRole;
    }

    long nativeHandle() {
        return nativeContext;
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

    private static native void nativeRelease(long nativeContext);
}
