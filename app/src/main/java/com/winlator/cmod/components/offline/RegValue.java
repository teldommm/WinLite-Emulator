package com.winlator.cmod.components.offline;

/** One registry value to write into a Wine registry file. */
public final class RegValue {
    public final String hive, key, name, type;
    public final Object data;

    public RegValue(String hive, String key, String name, String type, Object data) {
        this.hive = hive;
        this.key = key;
        this.name = name == null ? "" : name;
        this.type = type;
        this.data = data;
    }
}
