package com.winlator.cmod.lsfg;

import android.content.Context;
import android.net.Uri;

import com.winlator.cmod.core.FileUtils;
import java.io.File;
import java.nio.charset.StandardCharsets;

public final class LosslessScaling {
    public static final int STATUS_OK = 0;
    public static final int STATUS_NOT_INSTALLED = 1;
    public static final int STATUS_UNREADABLE_FILE = 2;
    public static final int STATUS_NOT_PORTABLE_EXECUTABLE = 3;
    public static final int STATUS_MISSING_SHADERS = 4;
    public static final int STATUS_INVALID_SHADERS = 5;
    public static final int STATUS_CACHE_UNUSABLE = 6;
    public static final int STATUS_TRANSLATION_FAILED = 7;

    public static final int VARIANT_NONE = 0;
    public static final int VARIANT_FP16 = 1;
    public static final int VARIANT_FP32 = 2;
    public static final int VARIANT_DXBC = 3;

    private static final String STORE_DIR = "lsfg";
    private static final String CACHE_FP32 = "shaders-fp32.cache";
    private static final String CACHE_FP16 = "shaders-fp16.cache";
    private static final String STAGED_DLL = "Lossless.staged";

    static {
        System.loadLibrary("ludashix11");
    }

    private LosslessScaling() {}

    public static File getStoreDir(Context context) {
        return new File(context.getFilesDir(), STORE_DIR);
    }

    public static File getCacheFile(Context context, boolean fp16) {
        return new File(getStoreDir(context), fp16 ? CACHE_FP16 : CACHE_FP32);
    }

    public static File resolveCacheFile(Context context, boolean preferFp16) {
        File preferred = getCacheFile(context, preferFp16);
        if (preferred.isFile()) return preferred;
        File fallback = getCacheFile(context, !preferFp16);
        return fallback.isFile() ? fallback : null;
    }

    public static int getStatus(Context context, boolean preferFp16) {
        File cache = resolveCacheFile(context, preferFp16);
        if (cache == null) return STATUS_NOT_INSTALLED;
        return nativeInspect(path(cache)) & 0xff;
    }

    public static int getVariant(Context context, boolean preferFp16) {
        File cache = resolveCacheFile(context, preferFp16);
        if (cache == null) return VARIANT_NONE;
        return nativeInspect(path(cache)) >>> 8;
    }

    public static String variantName(int variant) {
        switch (variant) {
            case VARIANT_FP16: return "spirv-fp16";
            case VARIANT_FP32: return "spirv-fp32";
            case VARIANT_DXBC: return "dxbc-translated";
            default: return "none";
        }
    }

    public static synchronized int installFrom(Context context, File dll) {
        if (dll == null || !dll.isFile()) return STATUS_NOT_INSTALLED;
        File store = getStoreDir(context);
        if (!store.isDirectory() && !store.mkdirs()) return STATUS_CACHE_UNUSABLE;

        return nativeInstall(path(dll), path(store));
    }

    public static synchronized int installFrom(Context context, Uri uri) {
        if (uri == null) return STATUS_NOT_INSTALLED;

        File staged = new File(context.getCacheDir(), STORE_DIR + File.separator + STAGED_DLL);
        File parent = staged.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
            return STATUS_CACHE_UNUSABLE;
        }

        try {
            if (!FileUtils.copy(context, uri, staged)) return STATUS_UNREADABLE_FILE;
            return installFrom(context, staged);
        } finally {
            staged.delete();
        }
    }

    private static byte[] path(File file) {
        return file.getAbsolutePath().getBytes(StandardCharsets.UTF_8);
    }

    private static native int nativeInstall(byte[] dll, byte[] directory);
    private static native int nativeInspect(byte[] cache);
}
