package org.libpag.pagx;

import android.graphics.Bitmap;

import org.extra.tools.LibraryLoadUtils;

/**
 * An image value that can be assigned to an image-typed PAGX ViewModel property. Instances are
 * immutable; the pixel data is copied or decoded when the image is created.
 */
public final class PAGXImage {
    static {
        LibraryLoadUtils.loadLibrary("pag");
    }

    private long nativeContext = 0;

    private PAGXImage(long nativeContext) {
        this.nativeContext = nativeContext;
    }

    /**
     * Creates an image by copying the pixels of the given bitmap. Returns null if the bitmap is
     * null or its config is not readable.
     */
    public static PAGXImage fromBitmap(Bitmap bitmap) {
        if (bitmap == null) {
            return null;
        }
        long handle = nativeFromBitmap(bitmap);
        return handle == 0 ? null : new PAGXImage(handle);
    }

    /**
     * Creates an image from encoded bytes (PNG, JPEG, WebP, etc.). Returns null if the data cannot
     * be decoded.
     */
    public static PAGXImage fromBytes(byte[] encoded) {
        if (encoded == null) {
            return null;
        }
        long handle = nativeFromBytes(encoded);
        return handle == 0 ? null : new PAGXImage(handle);
    }

    /**
     * Creates an image from a file path. Returns null if the file cannot be decoded.
     */
    public static PAGXImage fromFile(String path) {
        if (path == null) {
            return null;
        }
        long handle = nativeFromFile(path);
        return handle == 0 ? null : new PAGXImage(handle);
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

    private static native long nativeFromBitmap(Bitmap bitmap);

    private static native long nativeFromBytes(byte[] encoded);

    private static native long nativeFromFile(String path);

    private static native void nativeRelease(long nativeContext);
}
