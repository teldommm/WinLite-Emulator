package com.winlator.cmod.core;

import android.content.Context;
import android.content.res.AssetManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Environment;
import android.os.StatFs;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.RandomAccessFile;
import java.io.UnsupportedEncodingException;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.UUID;

public abstract class FileUtils {

    private static final String TAG = "FileUtils";

    public static byte[] read(Context context, String assetFile) {
        try (InputStream inStream = context.getAssets().open(assetFile)) {
            return StreamUtils.copyToByteArray(inStream);
        }
        catch (IOException e) {
            return null;
        }
    }

    public static byte[] read(File file) {
        try { return NativeFiles.load(NativeFiles.path(file)); }
        catch (IOException e) { return null; }
    }

    public static String readString(Context context, String assetFile) {
        byte[] data = read(context, assetFile);
        return data != null ? new String(data, StandardCharsets.UTF_8) : "";
    }

    public static String readString(File file) {
        byte[] data = read(file);
        return data != null ? new String(data, StandardCharsets.UTF_8) : "";
    }

    public static String readString(Context context, Uri uri) {
        StringBuilder sb = new StringBuilder();
        try (InputStream inputStream = context.getContentResolver().openInputStream(uri);
             BufferedReader reader = new BufferedReader(new InputStreamReader(inputStream))) {
            String line;
            while ((line = reader.readLine()) != null) sb.append(line);
            return sb.toString();
        }
        catch (IOException e) {
            return null;
        }
    }

    public static boolean write(File file, byte[] data) {
        try {
            NativeFiles.store(NativeFiles.path(file), data, null);
            return true;
        } catch (IOException e) { return false; }
    }

    public static boolean writeString(File file, String data) {
        return write(file, data.getBytes(StandardCharsets.UTF_8));
    }

    public static boolean symlink(File target, File link) {
        return symlink(target.getAbsolutePath(), link.getAbsolutePath());
    }

    public static boolean symlink(String target, String link) {
        try {
            NativeFiles.linkTo(target.getBytes(StandardCharsets.UTF_8), NativeFiles.path(new File(link)));
            return true;
        } catch (IOException e) { return false; }
    }

    public static boolean isSymlink(File file) {
        return Files.isSymbolicLink(file.toPath());
    }

    private static boolean remove(File file, boolean clear) {
        if (file == null) return false;
        try {
            NativeFiles.remove(NativeFiles.path(file), clear);
            return true;
        } catch (IOException e) { return false; }
    }

    public static boolean delete(File file) { return remove(file, false); }
    public static boolean clear(File file) { return remove(file, true); }

    public static boolean isEmpty(File file) {
        if (file == null) return true;
        try { return NativeFiles.empty(NativeFiles.path(file)); }
        catch (IOException e) { return false; }
    }

    public static boolean copy(File from, File to) { return copy(from, to, null); }

    public static boolean copy(File from, File to, Callback<File> callback) {
        return NativeFiles.copy(from, to, callback, 0);
    }

    public static boolean copyWithMode(File from, File to, int mode) {
        return NativeFiles.copy(from, to, null, mode);
    }

    public static boolean copy(Context context, Object src, File dst, Callback<File> callback) {
        if (src instanceof File) return copy((File) src, dst, callback);
        if (!(src instanceof Uri)) return false;
        if (context == null) throw new IllegalArgumentException("Context required for URI");
        try (InputStream input = context.getContentResolver().openInputStream((Uri) src)) {
            if (input == null) return false;
            NativeFiles.store(NativeFiles.path(dst), null, input);
        } catch (IOException | SecurityException e) { return false; }
        if (callback != null) callback.call(dst);
        return true;
    }

    public static boolean copy(Context context, Uri uri, File dest) {
        return copy(context, uri, dest, null);
    }

    public static boolean copy(Context context, String asset, File dst) {
        AssetManager assets = context.getAssets();
        try {
            String[] children = assets.list(asset);
            if (children != null && children.length != 0) {
                if (isSymlink(dst) || (!dst.isDirectory() && !dst.mkdirs())) return false;
                for (String child : children) {
                    if (!copy(context, StringUtils.addEndSlash(asset) + child, new File(dst, child))) return false;
                }
            } else {
                if (dst.isDirectory()) dst = new File(dst, getName(asset));
                try (InputStream input = assets.open(asset)) {
                    NativeFiles.store(NativeFiles.path(dst), null, input);
                }
            }
            return true;
        } catch (IOException e) { return false; }
    }

    public static ArrayList<String> readLines(File file) {
        ArrayList<String> lines = new ArrayList<>();
        try (FileInputStream fis = new FileInputStream(file)) {
            BufferedReader reader = new BufferedReader(new InputStreamReader(fis));
            String line;
            while ((line = reader.readLine()) != null) lines.add(line);
        }
        catch (IOException e) {
            e.printStackTrace();
        }
        return lines;
    }

    public static String getName(String path) {
        if (path == null) return "";
        path = StringUtils.removeEndSlash(path);
        int index = Math.max(path.lastIndexOf('/'), path.lastIndexOf('\\'));
        return path.substring(index + 1);
    }

    public static String getBasename(String path) {
        return getName(path).replaceFirst("\\.[^\\.]+$", "");
    }

    public static String getDirname(String path) {
        if (path == null) return "";
        path = StringUtils.removeEndSlash(path);
        int index = Math.max(path.lastIndexOf('/'), path.lastIndexOf('\\'));
        return path.substring(0, index);
    }

    public static void chmod(File file, int mode) {
        try {
            Os.chmod(file.getAbsolutePath(), mode);
        }
        catch (ErrnoException e) {}
    }

    public static File createTempFile(File parent, String prefix) {
        File tempFile = null;
        boolean exists = true;
        while (exists) {
            tempFile = new File(parent, prefix+"-"+ UUID.randomUUID().toString().replace("-", "")+".tmp");
            exists = tempFile.exists();
        }
        return tempFile;
    }

    public static String getFilePathFromUriUsingSAF(Context context, Uri uri) {
        Log.d(TAG, "getFilePathFromUriUsingSAF called with URI: " + uri.toString());

        // A folder or file picked in the app's own picker is stored as a file:// URI (or a bare
        // absolute path); there is nothing to resolve. Older SAF tree URIs fall through below.
        if ("file".equals(uri.getScheme())) return uri.getPath();
        if (uri.getScheme() == null && uri.getPath() != null && uri.getPath().startsWith("/")) return uri.getPath();

        String documentId;
        try {
            documentId = DocumentsContract.getTreeDocumentId(uri);
        } catch (IllegalArgumentException e) {
            Log.e(TAG, "Invalid URI: " + uri.toString(), e);
            return null;
        }

        Log.d(TAG, "Document ID: " + documentId);
        String[] split = documentId.split(":");
        String type = split[0];
        String path = split.length > 1 ? split[1] : "";

        try {
            path = URLDecoder.decode(path, "UTF-8");
        } catch (UnsupportedEncodingException e) {
            Log.e(TAG, "Error decoding path: " + path, e);
            return null;
        }

        if ("primary".equalsIgnoreCase(type)) {
            return Environment.getExternalStorageDirectory() + "/" + path;
        }

        String volumePath = "/storage/" + type + (path.isEmpty() ? "" : "/" + path);
        if (new File(volumePath).exists()) return volumePath;

        Log.w(TAG, volumePath + " is not accessible, falling back to /mnt/media_rw");
        return "/mnt/media_rw/" + type + "/" + path;
    }

    public static String getFilePathFromUri(Context context, Uri uri) {
        Log.d(TAG, "getFilePathFromUri called with URI: " + uri.toString());
        String filePath = getFilePathFromUriUsingSAF(context, uri);
        Log.d(TAG, "File path obtained: " + filePath);
        return filePath;
    }

    public static boolean contentEquals(File origin, File target) {
        try { return NativeFiles.equal(NativeFiles.path(origin), NativeFiles.path(target)); }
        catch (IOException e) { return false; }
    }

    public static long getSize(Context context, String assetFile) {
        try (InputStream inStream = context.getAssets().open(assetFile)) {
            return inStream.available();
        }
        catch (IOException e) {
            return 0;
        }
    }

    public static long getInternalStorageSize() {
        File dataDir = Environment.getDataDirectory();
        StatFs stat = new StatFs(dataDir.getPath());
        long blockSize = stat.getBlockSizeLong();
        long totalBlocks = stat.getBlockCountLong();
        return totalBlocks * blockSize;
    }

    public static boolean isDirectory(Context context, String assetFile) {
        try {
            String[] files = context.getAssets().list(assetFile);
            return files != null && files.length > 0;
        }
        catch (IOException e) {
            return false;
        }
    }

    public static int readInt(String path) {
        int result = 0;
        try {
            try (RandomAccessFile reader = new RandomAccessFile(path, "r")) {
                String line = reader.readLine();
                result = !line.isEmpty() ? Integer.parseInt(line) : 0;
            }
        }
        catch (Exception e) {}
        return result;
    }

    public static String readSymlink(File file) {
        try {
            return Files.readSymbolicLink(file.toPath()).toString();
        }
        catch (IOException e) {
            return "";
        }
    }

    public static String getFileSuffix(File file) {
        return getFileSuffix(file.getAbsolutePath());
    }

    public static String getFileSuffix(String path) {
        try {
            int lastDotIndex = path.lastIndexOf('.');
            return path.substring(lastDotIndex + 1);
        } catch (Exception e) {
            return "";
        }
    }

    public static File getFileFromUri(Context context, Uri uri) {
        Log.d(TAG, "getFileFromUri called with URI: " + uri.toString());

        String filePath = getFilePathFromUriUsingSAF(context, uri);
        if (filePath != null) {
            File file = new File(filePath);
            if (file.exists()) {
                return file;
            }
        }

        try {
            File tempFile = File.createTempFile("restore_", ".tmp", context.getCacheDir());
            if (copy(context, uri, tempFile)) return tempFile;
            tempFile.delete();
        } catch (IOException e) {
            Log.e(TAG, "Failed to open URI: " + uri.toString(), e);
        }

        return null;
    }

    public static String getUriFileName(Context context, Uri uri) {
        // A file:// URI has no content provider to ask for a display name.
        if ("file".equals(uri.getScheme())) {
            String path = uri.getPath();
            return path != null ? new File(path).getName() : null;
        }

        String fileName = null;
        Cursor cursor = context.getContentResolver().query(uri, null, null, null, null);

        if (cursor != null && cursor.moveToFirst()) {
            int nameIndex = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
            if (nameIndex != -1)
                fileName = cursor.getString(nameIndex);
            cursor.close();
        }

        return fileName;
    }

    public static boolean fileContainsAny(File file, String... markers) {
        byte[][] needles = new byte[markers.length][];
        for (int i = 0; i < markers.length; i++) needles[i] = markers[i].getBytes(StandardCharsets.US_ASCII);
        try { return NativeFiles.contains(NativeFiles.path(file), needles); }
        catch (IOException e) { return false; }
    }
}
