package com.winlator.cmod.components.offline;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.io.Closeable;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** Ordered Wine registry snapshot. Explicit save lets failed component installs discard edits. */
public final class WineRegistryFile implements Closeable {
    static { System.loadLibrary("winlite_files"); }
    private long handle;
    public int written;

    public WineRegistryFile(File path) throws IOException { this(path, false); }

    public WineRegistryFile(File path, boolean allowMissing) throws IOException {
        handle = nativeOpen(path.getAbsolutePath().getBytes(StandardCharsets.UTF_8), allowMissing);
    }

    private long openHandle() {
        if (handle == 0) throw new IllegalStateException("Registry is closed");
        return handle;
    }

    @Override public synchronized void close() {
        if (handle != 0) nativeClose(handle);
        handle = 0;
    }

    public synchronized void save() throws IOException { nativeSave(openHandle(), false); }
    public synchronized String get(String key, String name) { return nativeGet(openHandle(), key, name); }
    public synchronized boolean put(String key, String name, String raw) {
        return nativePut(openHandle(), key, name, raw, true);
    }
    public synchronized boolean set(String key, String name, String kind, Object data, boolean create) {
        String line = valueLine(name == null ? "" : name, kind, data);
        if (line == null) throw new IllegalArgumentException("Invalid registry type");
        return nativePut(openHandle(), key, name, line, create);
    }
    public synchronized void ensureKey(String key) { nativeKey(openHandle(), key, 0); }
    public synchronized boolean removeKeyIfEmpty(String key) { return nativeKey(openHandle(), key, 1); }
    public synchronized boolean removeKey(String key, boolean tree) {
        return nativeKey(openHandle(), key, tree ? 3 : 2);
    }
    public synchronized List<String> keys() { return Arrays.asList(nativeRows(openHandle(), false)); }
    public synchronized List<String[]> values() {
        String[] flat = nativeRows(openHandle(), true);
        List<String[]> rows = new ArrayList<>(flat.length / 3);
        for (int i=0; i<flat.length; i+=3) rows.add(new String[]{flat[i], flat[i+1], flat[i+2]});
        return rows;
    }
    public interface Journal {
        void prepare(String[] changes) throws IOException;
    }

    /** Persist the undo data before publishing a single hive. Any failure discards staged edits. */
    public static void transact(File file, List<RegValue> edits, Journal journal) throws IOException {
        if (edits.isEmpty()) return;
        String[] batch = new String[Math.multiplyExact(edits.size(), 3)];
        int i = 0;
        for (RegValue edit : edits) {
            if (!edits.get(0).hive.equals(edit.hive)) throw new IllegalArgumentException("Mixed hives");
            batch[i++] = edit.key;
            batch[i++] = edit.type.equals("key") ? null : edit.name;
            String line = null;
            if (!edit.type.equals("key") && !edit.type.equals("delete")) {
                line = valueLine(edit.name, edit.type, edit.data);
                if (line == null) throw new IllegalArgumentException("Invalid transaction value type");
            }
            batch[i++] = line;
        }
        try (WineRegistryFile hive = new WineRegistryFile(file)) {
            String[] changes = nativeStage(hive.openHandle(), batch);
            journal.prepare(changes);
            nativeSave(hive.openHandle(), true);
        }
    }

    private static native String[] nativeStage(long handle, String[] edits) throws IOException;
    private static native long nativeOpen(byte[] path, boolean allowMissing) throws IOException;
    private static native void nativeClose(long handle);
    private static native void nativeSave(long handle, boolean claimed) throws IOException;
    private static native String nativeGet(long handle, String key, String name);
    private static native boolean nativePut(long handle, String key, String name, String line, boolean create);
    private static native boolean nativeKey(long handle, String key, int op);
    private static native String[] nativeRows(long handle, boolean values);

    static String escape(String text, String extra) {
        StringBuilder out = new StringBuilder();
        for (int i = 0; i < text.length(); i++) {
            char c = text.charAt(i);
            if (c == '\\' || c == '"' || extra.indexOf(c) >= 0) out.append('\\').append(c);
            else if (c == '\n') out.append("\\n");
            else if (c == '\r') out.append("\\r");
            else if (c == '\t') out.append("\\t");
            else if (c == '\0') out.append("\\0");
            else if (c < ' ' || c > '~') out.append(String.format(Locale.ROOT, "\\x%04x", (int) c));
            else out.append(c);
        }
        return out.toString();
    }

    static String unescape(String text) {
        StringBuilder out = new StringBuilder();
        int i = 0;
        while (i < text.length()) {
            char c = text.charAt(i);
            if (c != '\\' || i + 1 >= text.length()) {
                out.append(c);
                i++;
                continue;
            }
            char next = text.charAt(i + 1);
            if (next == 'x') {
                int j = i + 2;
                while (j < text.length() && j < i + 6 && Character.digit(text.charAt(j), 16) >= 0) j++;
                if (j > i + 2) {
                    out.append((char) Integer.parseInt(text.substring(i + 2, j), 16));
                    i = j;
                    continue;
                }
            }
            switch (next) {
                case 'n': out.append('\n'); break;
                case 'r': out.append('\r'); break;
                case 't': out.append('\t'); break;
                case '0': out.append('\0'); break;
                default: out.append(next); break;
            }
            i += 2;
        }
        return out.toString();
    }

    /** name=data as one registry file line; null for a kind that has no line of its own. */
    static String valueLine(String name, String kind, Object data) {
        String head = name.isEmpty() ? "@" : "\"" + escape(name, "") + "\"";
        switch (kind) {
            case "sz": return head + "=\"" + escape(String.valueOf(data), "") + "\"";
            case "expand_sz": return head + "=str(2):\"" + escape(String.valueOf(data), "") + "\"";
            case "multi_sz": {
                StringBuilder all = new StringBuilder();
                if (data instanceof List) for (Object p : (List<?>) data) all.append(p).append('\0');
                else all.append(data).append('\0');
                return head + "=str(7):\"" + escape(all.toString(), "") + "\"";
            }
            case "dword": {
                long v = data instanceof Number ? ((Number) data).longValue() : Long.parseLong(String.valueOf(data).trim());
                return head + "=dword:" + String.format(Locale.ROOT, "%08x", v & 0xFFFFFFFFL);
            }
            case "binary": {
                String digits = String.valueOf(data).toLowerCase(Locale.ROOT).replaceAll("[^0-9a-f]", "");
                StringBuilder b = new StringBuilder(head).append("=hex:");
                for (int i = 0; i + 1 < digits.length(); i += 2) {
                    if (i > 0) b.append(i % 48 == 0 ? ",\\\n  " : ",");
                    b.append(digits, i, i + 2);
                }
                return b.toString();
            }
            default: return null;
        }
    }

    private static final Pattern STRING_LINE = Pattern.compile("^(?:@|\"(?:[^\"\\\\]|\\\\.)*\")=(?:str\\(2\\):)?\"((?:[^\"\\\\]|\\\\.)*)\"\\s*$");
    /** The text of a string value line (plain or str(2)), or null for any other kind. */
    public static String stringOf(String line) {
        Matcher m = STRING_LINE.matcher(line);
        return m.matches() ? unescape(m.group(1)) : null;
    }

    /** Writes [v] (its hive's file is this one); counts it in [written] when it changed anything. */
    public synchronized void apply(RegValue v) {
        if (v.type.equals("key")) {
            ensureKey(v.key);
            return;
        }
        String current = get(v.key, v.name);
        String line;
        if (v.type.equals("append") || v.type.equals("prepend")) {
            line = listLine(v.name, current, String.valueOf(v.data), v.separator, v.type.equals("append"));
        } else {
            line = valueLine(v.name, v.type, v.data);
        }
        if (line == null) return;
        if (!line.equals(current) && put(v.key, v.name, line)) written++;
    }

    /** [current] (a string value line) with [item] added to its list, or null when it would be empty. */
    static String listLine(String name, String current, String item, String separator, boolean atEnd) {
        String text = current != null ? stringOf(current) : "";
        if (text == null) return current;  // not a string value: left as it is
        List<String> items = new ArrayList<>();
        for (String part : text.split(Pattern.quote(separator), -1)) {
            if (!part.isEmpty() && !part.equalsIgnoreCase(item)) items.add(part);
        }
        if (atEnd) items.add(item);
        else items.add(0, item);
        boolean expand = current == null || current.contains("=str(2):");
        return valueLine(name, expand ? "expand_sz" : "sz", String.join(separator, items));
    }
}
