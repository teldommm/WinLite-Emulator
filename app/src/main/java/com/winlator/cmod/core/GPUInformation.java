package com.winlator.cmod.core;

import android.content.Context;
import android.os.Build;
import com.winlator.cmod.contents.AdrenotoolsManager;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Locale;

public final class GPUInformation {
    private GPUInformation() {}
    static { System.loadLibrary("winlator"); }

    private static final class Device {
        final String version, renderer;
        final int vendor;
        final String[] extensions;

        Device(String version, int vendor, String renderer, String[] extensions) {
            this.version = version;
            this.vendor = vendor;
            this.renderer = renderer;
            this.extensions = extensions;
        }
    }

    private static final Device UNKNOWN = new Device("Unknown", 0, "Unknown", new String[0]);
    private static final HashMap<String, Device> devices = new HashMap<>();
    private static native byte[] probe(byte[] paths, boolean negotiate);

    public static void invalidateDriver(String id) {
        synchronized (AdrenotoolsManager.class) {
            devices.remove(id);
        }
    }

    // Serialize probes with driver publication and removal. Never retain a Context.
    private static Device device(String name, Context context) {
        String id = name == null ? "System" : name;
        boolean custom = !"System".equals(id);
        if (custom && (context == null || id.isEmpty())) return UNKNOWN;
        synchronized (AdrenotoolsManager.class) {
            Device cached = devices.get(id);
            if (cached != null) return cached;
            byte[] paths = null;
            if (custom) {
                AdrenotoolsManager manager = new AdrenotoolsManager(context);
                String library = manager.getLibraryName(id);
                if (library.isEmpty()) return UNKNOWN;
                String dir = manager.getDriverPath(id);
                File temp = new File(dir, "temp");
                if (!temp.isDirectory() && !temp.mkdir() && !temp.isDirectory()) return UNKNOWN;
                String hooks = AppUtils.getNativeLibDir(context);
                if (hooks == null || hooks.isEmpty()) return UNKNOWN;
                paths = (hooks + '\0' + dir + '\0' + library).getBytes(StandardCharsets.UTF_8);
            }
            byte[] data = probe(paths, Build.VERSION.SDK_INT <= 32);
            if (data == null) return UNKNOWN;
            // Completion flag followed by NUL-separated version, vendor, renderer and extensions.
            String[] fields = new String(data, 1, data.length - 1, StandardCharsets.UTF_8).split("\0");
            Device value = new Device(fields[0], (int) Long.parseLong(fields[1]), fields[2],
                    Arrays.copyOfRange(fields, 3, fields.length));
            if (data[0] == '1') devices.put(id, value);
            return value;
        }
    }

    public static boolean isAdrenoGPU(Context context) {
        return getRenderer(null, context).toLowerCase(Locale.ROOT).contains("adreno");
    }

    public static boolean isDriverSupported(String name, Context context) {
        if (name != null && !"System".equals(name) && !isAdrenoGPU(context)) return false;
        return !getRenderer(name, context).toLowerCase(Locale.ROOT).contains("unknown");
    }

    public static String getVulkanVersion(String name, Context context) { return device(name, context).version; }
    public static int getVendorID(String name, Context context) { return device(name, context).vendor; }
    public static String getRenderer(String name, Context context) { return device(name, context).renderer; }
    public static String[] enumerateExtensions(String name, Context context) {
        return device(name, context).extensions.clone();
    }
}
