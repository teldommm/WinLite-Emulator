package com.winlator.cmod.inputcontrols;

import android.util.JsonReader;
import android.util.JsonToken;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.IOException;
import java.util.EnumMap;

public final class ControlAppearance {
    public enum Layer {
        FILL("fill"),
        SYMBOL("symbol"),
        OUTLINE("outline"),
        PRESSED_FILL("pressedFill"),
        PRESSED_SYMBOL("pressedSymbol"),
        PRESSED_OUTLINE("pressedOutline"),
        STICK_CAP("stickCap"),
        STICK_CAP_OUTLINE("stickCapOutline"),
        HELD_STICK_CAP("heldStickCap"),
        HELD_STICK_CAP_OUTLINE("heldStickCapOutline");

        private final String key;

        Layer(String key) {
            this.key = key;
        }

        public Layer idleLayer() {
            return switch (this) {
                case PRESSED_FILL -> FILL;
                case PRESSED_SYMBOL -> SYMBOL;
                case PRESSED_OUTLINE -> OUTLINE;
                case HELD_STICK_CAP -> STICK_CAP;
                case HELD_STICK_CAP_OUTLINE -> STICK_CAP_OUTLINE;
                default -> this;
            };
        }

        public boolean usesPressedPreview() {
            return idleLayer() != this;
        }
    }

    private static final Layer[] LAYERS = Layer.values();
    public static final ControlAppearance DEFAULT = new ControlAppearance(new EnumMap<>(Layer.class));

    private final EnumMap<Layer, Integer> colors;

    private ControlAppearance(EnumMap<Layer, Integer> colors) {
        this.colors = colors;
    }

    // Null means inherited. Zero is a valid transparent color.
    public Integer getColor(Layer layer) {
        return colors.get(layer);
    }

    public ControlAppearance withColor(Layer layer, Integer color) {
        EnumMap<Layer, Integer> updated = new EnumMap<>(colors);
        if (color == null) updated.remove(layer);
        else updated.put(layer, color);
        return new ControlAppearance(updated);
    }

    void writeTo(JSONObject parent) throws JSONException {
        if (colors.isEmpty()) return;
        JSONObject data = new JSONObject();
        for (Layer layer : LAYERS) {
            Integer color = colors.get(layer);
            if (color != null) data.put(layer.key, color);
        }
        parent.put("appearance", data);
    }

    static ControlAppearance fromJson(JSONObject data) {
        if (data == null) return DEFAULT;
        EnumMap<Layer, Integer> colors = new EnumMap<>(Layer.class);
        for (Layer layer : LAYERS) {
            Object value = data.opt(layer.key);
            if (value instanceof Integer) colors.put(layer, (Integer) value);
        }
        return new ControlAppearance(colors);
    }

    static ControlAppearance read(JsonReader reader) throws IOException {
        if (reader.peek() != JsonToken.BEGIN_OBJECT) {
            reader.skipValue();
            return DEFAULT;
        }
        EnumMap<Layer, Integer> colors = new EnumMap<>(Layer.class);
        reader.beginObject();
        while (reader.hasNext()) {
            String key = reader.nextName();
            Layer match = null;
            for (Layer layer : LAYERS) {
                if (layer.key.equals(key)) {
                    match = layer;
                    break;
                }
            }
            if (match == null || reader.peek() != JsonToken.NUMBER) {
                reader.skipValue();
            } else {
                // Consume before parsing so a malformed optional value cannot abort the profile.
                try {
                    colors.put(match, Integer.parseInt(reader.nextString()));
                } catch (NumberFormatException ignored) {
                }
            }
        }
        reader.endObject();
        return new ControlAppearance(colors);
    }
}
