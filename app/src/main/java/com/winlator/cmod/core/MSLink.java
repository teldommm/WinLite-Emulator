package com.winlator.cmod.core;

import com.winlator.cmod.container.NativeShortcut;
import android.content.Context;

import com.winlator.cmod.xenvironment.ImageFs;

import java.io.File;
import java.io.IOException;

public abstract class MSLink {
    public static final byte SW_SHOWNORMAL = 1;
    public static final byte SW_SHOWMAXIMIZED = 3;
    public static final byte SW_SHOWMINNOACTIVE = 7;

    public static final class Options {
        public String targetPath;
        public String cmdArgs;
        public String iconLocation;
        public int iconIndex;
        public int fileSize;
        public int showCommand = SW_SHOWNORMAL;
    }

    public static void createFile(Options options, File outputFile) {
        try {
            NativeWindows.writeLink(NativeFiles.path(outputFile), options.targetPath, options.cmdArgs,
                    options.iconLocation, options.iconIndex, options.fileSize, options.showCommand);
        } catch (IOException e) {
            android.util.Log.w("MSLink", "Cannot write shortcut", e);
        }
    }

    public static boolean createDesktopFile(File file, Context context) {
        try {
            String[] link = NativeWindows.readLink(NativeFiles.path(file));
            String name = FileUtils.getBasename(file.getName());
            String entry = NativeShortcut.create(name, ImageFs.find(context).wineprefix,
                    link[0], link[1], null, -1, true);
            return FileUtils.writeString(new File(file.getParentFile(), name + ".desktop"), entry);
        } catch (IOException e) { return false; }
    }
}
