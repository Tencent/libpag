package org.libpag.pagx;

import android.content.res.AssetManager;

import org.extra.tools.LibraryLoadUtils;

/**
 * Registers fonts for PAGX documents. A document can only use fonts registered here (or through a
 * FontConfig supplied when laying it out); families are not substituted from the system by name.
 * Register fonts before loading a document: scenes already created are not re-laid out.
 */
public final class PAGXFonts {
    static {
        LibraryLoadUtils.loadLibrary("pag");
    }

    private PAGXFonts() {
    }

    /**
     * Registers one face of a font file under an explicit key. Use this for TTC collections or when
     * the file's own names differ from the names used in documents.
     */
    public static boolean register(String path, int ttcIndex, String family, String style) {
        if (path == null || family == null || style == null) {
            return false;
        }
        return nativeRegisterPath(path, ttcIndex, family, style);
    }

    /**
     * Registers one face of an in-memory font file under an explicit key.
     */
    public static boolean register(byte[] data, int ttcIndex, String family, String style) {
        if (data == null || family == null || style == null) {
            return false;
        }
        return nativeRegisterBytes(data, ttcIndex, family, style);
    }

    /**
     * Registers one face of a font stored in the assets of the app under an explicit key.
     */
    public static boolean registerAsset(AssetManager assets, String assetPath, int ttcIndex,
                                        String family, String style) {
        if (assets == null || assetPath == null || family == null || style == null) {
            return false;
        }
        return nativeRegisterAsset(assets, assetPath, ttcIndex, family, style);
    }

    /**
     * Finds the system font file that provides the given family and style and registers it under
     * that key. Returns false when the system has no matching font.
     */
    public static boolean registerSystem(String family, String style) {
        if (family == null || style == null) {
            return false;
        }
        return nativeRegisterSystem(family, style);
    }

    private static native boolean nativeRegisterPath(String path, int ttcIndex, String family,
                                                     String style);

    private static native boolean nativeRegisterBytes(byte[] data, int ttcIndex, String family,
                                                      String style);

    private static native boolean nativeRegisterAsset(AssetManager assets, String assetPath,
                                                      int ttcIndex, String family, String style);

    private static native boolean nativeRegisterSystem(String family, String style);
}
