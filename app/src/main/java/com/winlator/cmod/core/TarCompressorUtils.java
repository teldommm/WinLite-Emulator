package com.winlator.cmod.core;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.net.Uri;
import android.util.Log;

import com.winlator.cmod.contents.D7VKManager;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.UncheckedIOException;

public abstract class TarCompressorUtils {
    public enum Type {XZ, ZSTD}

    public interface ExclusionFilter {
        boolean shouldInclude(File file);
    }

    public interface OnExtractProgressListener {
        void onProgress(int progress);
    }

    private static final class ProgressInputStream extends FilterInputStream {
        private final long totalBytes;
        private final OnExtractProgressListener listener;
        private long bytesRead;
        private int lastProgress = Integer.MIN_VALUE;

        private ProgressInputStream(InputStream input, long totalBytes, OnExtractProgressListener listener) {
            super(input);
            this.totalBytes = totalBytes;
            this.listener = listener;
            reportProgress();
        }

        private void reportProgress() {
            int progress = totalBytes > 0
                    ? (int)Math.min(100L, (bytesRead * 100L) / totalBytes)
                    : -1;
            if (progress != lastProgress) {
                lastProgress = progress;
                listener.onProgress(progress);
            }
        }

        @Override
        public int read() throws IOException {
            int value = super.read();
            if (value >= 0) {
                bytesRead++;
                reportProgress();
            }
            return value;
        }

        @Override
        public int read(byte[] buffer, int offset, int length) throws IOException {
            int count = super.read(buffer, offset, length);
            if (count > 0) {
                bytesRead += count;
                reportProgress();
            }
            return count;
        }
    }

    private static int codec(Type type) {
        return type == Type.XZ ? NativeArchive.XZ : NativeArchive.ZSTD;
    }

    public static void compress(Type type, File file, File destination, int level) {
        compress(type, new File[]{file}, destination, level, null);
    }

    public static void compress(Type type, File file, File destination, int level, ExclusionFilter filter) {
        compress(type, new File[]{file}, destination, level, filter);
    }

    public static void compress(Type type, File[] files, File destination, int level, ExclusionFilter filter) {
        create(files, destination, codec(type), level, filter);
    }

    public static void archive(File[] files, File destination, ExclusionFilter filter) {
        create(files, destination, NativeArchive.TAR, 0, filter);
    }

    private static void create(File[] files, File destination, int codec, int level, ExclusionFilter filter) {
        try {
            NativeArchive.create(files, destination, codec, level, filter == null ? null : filter::shouldInclude);
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    public static boolean extractRegularAsset(Type type, Context context, String asset, File destination) {
        try {
            return unpack(type, context.getAssets().open(asset), destination, null, NativeArchive.NO_LINKS);
        } catch (IOException e) {
            return false;
        }
    }

    public static boolean extract(Type type, Context context, String assetFile, File destination) {
        return extract(type, context, assetFile, destination, null);
    }

    public static boolean extract(Type type, Context context, String assetFile, File destination, OnExtractFileListener onExtractFileListener) {
        if (type == Type.ZSTD && D7VKManager.isD7VKAssetRequest(assetFile)) {
            return D7VKManager.applyInstalled(context, D7VKManager.selectionFromAssetRequest(assetFile), destination);
        }
        try {
            return unpack(type, context.getAssets().open(assetFile), destination, onExtractFileListener, NativeArchive.BUNDLED_LINKS);
        }
        catch (IOException e) {
            return false;
        }
    }

    public static boolean extract(Type type, Context context, Uri source, File destination) {
        return extract(type, context, source, destination, null);
    }

    public static boolean extract(Type type, Context context, Uri source, File destination,
                                  OnExtractFileListener onExtractFileListener) {
        return extract(type, context, source, destination, onExtractFileListener, null);
    }

    public static boolean extract(Type type, Context context, Uri source, File destination,
                                  OnExtractFileListener onExtractFileListener,
                                  OnExtractProgressListener progressListener) {
        if (source == null) return false;
        try {
            InputStream input;
            long totalBytes = -1;
            if (source.toString().startsWith("/")) {
                File sourceFile = new File(source.toString());
                totalBytes = sourceFile.length();
                input = new FileInputStream(sourceFile);
            } else {
                try (AssetFileDescriptor descriptor =
                             context.getContentResolver().openAssetFileDescriptor(source, "r")) {
                    if (descriptor != null) totalBytes = descriptor.getLength();
                } catch (IOException ignored) {
                }
                input = context.getContentResolver().openInputStream(source);
            }

            if (progressListener != null && input != null) {
                input = new ProgressInputStream(input, totalBytes, progressListener);
            }
            boolean result = unpack(type, input, destination, onExtractFileListener, NativeArchive.INTERNAL_LINKS);
            if (result && progressListener != null) progressListener.onProgress(100);
            return result;
        }
        catch (FileNotFoundException e) {
            return false;
        }
    }

    public static boolean extract(Type type, File source, File destination) {
        return extract(type, source, destination, null);
    }

    public static boolean extract(Type type, File source, File destination, OnExtractFileListener onExtractFileListener) {
        if (source == null || !source.isFile()) return false;
        try {
            return unpack(type, new FileInputStream(source), destination, onExtractFileListener, NativeArchive.INTERNAL_LINKS);
        }
        catch (FileNotFoundException e) {
            return false;
        }
    }

    private static boolean unpack(Type type, InputStream source, File destination,
                                  OnExtractFileListener listener, int links) {
        if (source == null) return false;
        try (InputStream input = source) {
            NativeArchive.extract(input, destination, codec(type), links, listener);
            return true;
        } catch (IOException e) {
            Log.w("TarCompressorUtils", "Archive extraction failed", e);
            return false;
        }
    }
}
