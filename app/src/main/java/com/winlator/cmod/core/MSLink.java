package com.winlator.cmod.core;

import android.content.Context;

import com.winlator.cmod.xenvironment.ImageFs;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

public abstract class MSLink {
    public static final byte SW_SHOWNORMAL = 1;
    public static final byte SW_SHOWMAXIMIZED = 3;
    public static final byte SW_SHOWMINNOACTIVE = 7;
    static { System.loadLibrary("winlite_files"); }

    public static final class Options {
        public String targetPath;
        public String cmdArgs;
        public String iconLocation;
        public int iconIndex;
        public int fileSize;
        public int showCommand = SW_SHOWNORMAL;
    }

    public static void createFile(String targetPath, File outputFile) {
        Options options = new Options();
        options.targetPath = targetPath;
        createFile(options, outputFile);
    }

    private static native byte[] readLink(byte[] file) throws IOException;
    private static native void writeLink(byte[] file, byte[] target, byte[] args, byte[] icon,
                                         int index, int size, int show) throws IOException;

    private static byte[] wide(String text) {
        return (text == null ? "" : text).getBytes(StandardCharsets.UTF_16LE);
    }

    public static void createFile(Options options, File outputFile) {
        try {
            writeLink(NativeFiles.path(outputFile), wide(options.targetPath), wide(options.cmdArgs),
                    wide(options.iconLocation), options.iconIndex, options.fileSize, options.showCommand);
        } catch (IOException e) {
            android.util.Log.w("MSLink", "Cannot write shortcut", e);
        }
    }

    private static String[] read(File file) throws IOException {
        String data = new String(readLink(NativeFiles.path(file)), StandardCharsets.UTF_16LE);
        int split = data.indexOf('\0');
        return new String[]{data.substring(0, split), data.substring(split + 1)};
    }

    public static String parseFilePath(File file) {
        try { return read(file)[0]; }
        catch (IOException e) { return ""; }
    }

    public static boolean createDesktopFile(File file, Context context) {
        try {
            String[] link = read(file);
            String name = file.getName();
            name = name.substring(0, name.lastIndexOf('.'));
            if (name.contains("\n") || name.contains("\r") || link[0].contains("\"")) return false;
            String command = "\"" + link[0] + "\"" + (link[1].isEmpty() ? "" : " " + link[1]);
            String entry = "[Desktop Entry]\nName=" + name + "\nExec=env WINEPREFIX=\"" +
                    ImageFs.find(context).wineprefix + "\" wine " + command.replace("\\", "\\\\\\\\") +
                    "\nType=Application\nStartupNotify=True\n";
            return FileUtils.writeString(new File(file.getParentFile(), name + ".desktop"), entry);
        } catch (IOException e) { return false; }
    }
}
