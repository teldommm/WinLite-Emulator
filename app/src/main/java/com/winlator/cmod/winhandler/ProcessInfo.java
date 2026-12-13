package com.winlator.cmod.winhandler;

import android.graphics.Bitmap;
import com.winlator.cmod.core.StringUtils;
import com.winlator.cmod.ui.ProcessRowData;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;

/** Immutable row retained for as long as its guest data and icon stay unchanged. */
final class ProcessInfo {
    static final int SIZE = 58;
    private final String name;
    private final long memory;
    private final int affinity;
    private final boolean wow64;
    private final Bitmap icon;
    final ProcessRowData row;

    private ProcessInfo(int pid, String name, long memory, int affinity, boolean wow64, Bitmap icon) {
        this.name = name;
        this.memory = memory;
        this.affinity = affinity;
        this.wow64 = wow64;
        this.icon = icon;
        String label = memory < 0 || memory >= (1L << 50) ? "—" : StringUtils.formatBytes(memory);
        row = new ProcessRowData(pid, name, wow64 ? name + " *32" : name,
                "PID: " + pid, label, affinity, icon);
    }

    static ProcessInfo read(ByteBuffer data, int offset, int pid, Bitmap icon, ProcessInfo old) {
        long memory = data.getLong(offset + 13);
        int affinity = data.getInt(offset + 21);
        boolean wow64 = data.get(offset + 25) == 1;
        int start = offset + 26, end = start;
        while (end < offset + SIZE && data.get(end) != 0) ++end;
        String name = new String(data.array(), start, end - start, StandardCharsets.UTF_8);
        if (old != null && old.memory == memory && old.affinity == affinity &&
                old.wow64 == wow64 && old.icon == icon && old.name.equals(name)) return old;
        return new ProcessInfo(pid, name, memory, affinity, wow64, icon);
    }
}
