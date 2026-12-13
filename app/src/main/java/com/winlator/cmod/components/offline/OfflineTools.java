package com.winlator.cmod.components.offline;

import com.winlator.cmod.core.NativeFileIndex;
import java.io.File;
import java.util.List;

/** File helpers shared by the component engine. */
public abstract class OfflineTools {
    private OfflineTools() {
    }

    /** Every regular file under [root] (symbolic links left alone), sorted by path. */
    public static List<File> walkFiles(File root) {
        return NativeFileIndex.walkFiles(root);
    }
}
