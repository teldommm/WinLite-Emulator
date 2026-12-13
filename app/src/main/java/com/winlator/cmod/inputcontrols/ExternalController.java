package com.winlator.cmod.inputcontrols;

import com.winlator.cmod.math.NativeInput;

import android.content.Context;
import android.content.SharedPreferences;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import androidx.annotation.Nullable;
import androidx.preference.PreferenceManager;


import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Set;

public class ExternalController {
    private static final String BLOCKED_DEVICES = "blocked_controller_descriptors";
    private static volatile SharedPreferences devicePreferences;

    public static void initializeDevicePreferences(Context context) {
        devicePreferences = PreferenceManager.getDefaultSharedPreferences(context.getApplicationContext());
    }

    public static boolean isBlocked(String descriptor) {
        SharedPreferences preferences = devicePreferences;
        return preferences != null && preferences.getStringSet(BLOCKED_DEVICES, java.util.Collections.emptySet())
                .contains(descriptor);
    }

    public static void setBlocked(String descriptor, boolean blocked) {
        SharedPreferences preferences = devicePreferences;
        if (preferences == null) return;
        Set<String> descriptors = new HashSet<>(
                preferences.getStringSet(BLOCKED_DEVICES, java.util.Collections.emptySet()));
        if (blocked) descriptors.add(descriptor);
        else descriptors.remove(descriptor);
        preferences.edit().putStringSet(BLOCKED_DEVICES, descriptors).apply();
    }

    public static final byte IDX_BUTTON_A = 0;
    public static final byte IDX_BUTTON_B = 1;
    public static final byte IDX_BUTTON_X = 2;
    public static final byte IDX_BUTTON_Y = 3;
    public static final byte IDX_BUTTON_L1 = 4;
    public static final byte IDX_BUTTON_R1 = 5;
    public static final byte IDX_BUTTON_SELECT = 6;
    public static final byte IDX_BUTTON_START = 7;
    public static final byte IDX_BUTTON_L3 = 8;
    public static final byte IDX_BUTTON_R3 = 9;
    public static final byte IDX_BUTTON_L2 = 10;
    public static final byte IDX_BUTTON_R2 = 11;
    private String name;
    private String id;
    private int deviceId = -1;
    private final ArrayList<ExternalControllerBinding> controllerBindings = new ArrayList<>();
    /** Raw state of the physical controller (after the stick dead zone). */
    public final GamepadState state = new GamepadState();
    /** What the profile's gamepad bindings produce (written by InputControlsView). */
    public final GamepadState remappedState = new GamepadState();
    /** Merged state sent to the game, see {@link #buildOutputState()}. */
    private final GamepadState outputState = new GamepadState();

    // Device capabilities, probed once per device id: whether the D-pad comes as a HAT axis (else
    // as KEYCODE_DPAD_* keys) and whether the triggers are analog axes (else only BUTTON_L2/R2).
    private int capsDeviceId = Integer.MIN_VALUE;
    private boolean hasHat = false;
    private boolean hasAnalogTriggers = false;
    private float triggerLAxis = 0f, triggerRAxis = 0f;
    private boolean triggerLKey = false, triggerRKey = false;

    public String getName() {
        return name;
    }

    public void setName(String name) {
        this.name = name;
    }

    public String getId() {
        return id;
    }

    public void setId(String id) {
        this.id = id;
    }

    // Remove static keyword
    public static final HashMap<Byte, Byte> buttonMappings = new HashMap<>();

    private boolean triggerLPressedViaButton = false;
    private boolean triggerRPressedViaButton = false;

    public int getDeviceId() {
        if (this.deviceId == -1) {
            for (int deviceId : InputDevice.getDeviceIds()) {
                InputDevice device = InputDevice.getDevice(deviceId);
                if (device != null && device.getDescriptor().equals(id)) {
                    this.deviceId = deviceId;
                    break;
                }
            }
        }
        return this.deviceId;
    }

    /** Called when the controller was found again by descriptor under a new device id (reconnect). */
    public void setDeviceId(int deviceId) {
        this.deviceId = deviceId;
    }

    private void probeCaps(InputDevice device) {
        if (device == null || device.getId() == capsDeviceId) return;
        capsDeviceId = device.getId();
        hasHat = device.getMotionRange(MotionEvent.AXIS_HAT_X) != null
                || device.getMotionRange(MotionEvent.AXIS_HAT_Y) != null;
        hasAnalogTriggers = device.getMotionRange(MotionEvent.AXIS_LTRIGGER) != null
                || device.getMotionRange(MotionEvent.AXIS_BRAKE) != null
                || device.getMotionRange(MotionEvent.AXIS_RTRIGGER) != null
                || device.getMotionRange(MotionEvent.AXIS_GAS) != null;
    }

    /** True when L2/R2 are analog axes; false for digital-only triggers (Switch Pro, Joy-Con...). */
    public boolean hasAnalogTriggers() {
        // Probed here too: a key event can reach the bindings before any motion event did.
        int id = getDeviceId();
        if (id != capsDeviceId && id != -1) probeCaps(InputDevice.getDevice(id));
        return hasAnalogTriggers;
    }

    /** Clears every input, e.g. after the device was disconnected while something was held. */
    public void resetState() {
        state.copy(new GamepadState());
        remappedState.copy(new GamepadState());
        triggerLAxis = triggerRAxis = 0f;
        triggerLKey = triggerRKey = false;
    }

    /**
     * State for the game: the raw physical state with every bound input taken out, plus what the
     * bindings produce. Inputs without a binding pass straight through (they used to be dropped
     * as soon as the profile had any binding for this controller).
     */
    public GamepadState buildOutputState() {
        GamepadState out = outputState;
        out.copy(state);
        if (controllerBindings.isEmpty()) return out;

        for (ExternalControllerBinding binding : controllerBindings) {
            if (binding.getBinding() == Binding.NONE) continue;
            maskSource(out, binding.getKeyCode());
        }

        GamepadState r = remappedState;
        out.buttons |= r.buttons;
        for (int i = 0; i < 4; i++) out.dpad[i] |= r.dpad[i];
        if (r.thumbLX != 0) out.thumbLX = r.thumbLX;
        if (r.thumbLY != 0) out.thumbLY = r.thumbLY;
        if (r.thumbRX != 0) out.thumbRX = r.thumbRX;
        if (r.thumbRY != 0) out.thumbRY = r.thumbRY;
        out.triggerL = Math.max(out.triggerL, r.triggerL);
        out.triggerR = Math.max(out.triggerR, r.triggerR);
        return out;
    }

    private static void maskSource(GamepadState out, int keyCode) {
        switch (keyCode) {
            case KeyEvent.KEYCODE_DPAD_UP: out.dpad[0] = false; return;
            case KeyEvent.KEYCODE_DPAD_RIGHT: out.dpad[1] = false; return;
            case KeyEvent.KEYCODE_DPAD_DOWN: out.dpad[2] = false; return;
            case KeyEvent.KEYCODE_DPAD_LEFT: out.dpad[3] = false; return;
            case ExternalControllerBinding.AXIS_X_NEGATIVE:
            case ExternalControllerBinding.AXIS_X_POSITIVE: out.thumbLX = 0; return;
            case ExternalControllerBinding.AXIS_Y_NEGATIVE:
            case ExternalControllerBinding.AXIS_Y_POSITIVE: out.thumbLY = 0; return;
            case ExternalControllerBinding.AXIS_Z_NEGATIVE:
            case ExternalControllerBinding.AXIS_Z_POSITIVE: out.thumbRX = 0; return;
            case ExternalControllerBinding.AXIS_RZ_NEGATIVE:
            case ExternalControllerBinding.AXIS_RZ_POSITIVE: out.thumbRY = 0; return;
        }
        int idx = getButtonIdxByKeyCode(keyCode);
        if (idx == IDX_BUTTON_L2) out.triggerL = 0;
        else if (idx == IDX_BUTTON_R2) out.triggerR = 0;
        if (idx != -1) out.setPressed(idx, false);
    }

    public boolean isConnected() {
        for (int deviceId : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(deviceId);
            if (device != null && device.getDescriptor().equals(id)) return true;
        }
        return false;
    }

    public ExternalControllerBinding getControllerBinding(int keyCode) {
        for (ExternalControllerBinding controllerBinding : controllerBindings) {
            if (controllerBinding.getKeyCode() == keyCode) return controllerBinding;
        }
        return null;
    }

    public ExternalControllerBinding getControllerBindingAt(int index) {
        return controllerBindings.get(index);
    }

    public void addControllerBinding(ExternalControllerBinding controllerBinding) {
        if (getControllerBinding(controllerBinding.getKeyCode()) == null) controllerBindings.add(controllerBinding);
    }

    public void removeControllerBinding(ExternalControllerBinding controllerBinding) {
        controllerBindings.remove(controllerBinding);
    }

    public byte getMappedButton(byte originalButton) {
        byte mappedButton = buttonMappings.getOrDefault(originalButton, originalButton);
        return mappedButton;
    }

    public int getControllerBindingCount() {
        return controllerBindings.size();
    }

    public JSONObject toJSONObject() {
        try {
            if (controllerBindings.isEmpty()) return null;
            JSONObject controllerJSONObject = new JSONObject();
            controllerJSONObject.put("id", id);
            controllerJSONObject.put("name", name);

            JSONArray controllerBindingsJSONArray = new JSONArray();
            for (ExternalControllerBinding controllerBinding : controllerBindings) controllerBindingsJSONArray.put(controllerBinding.toJSONObject());
            controllerJSONObject.put("controllerBindings", controllerBindingsJSONArray);

            return controllerJSONObject;
        }
        catch (JSONException e) {
            return null;
        }
    }

    @Override
    public boolean equals(@Nullable Object obj) {
        return obj instanceof ExternalController ? ((ExternalController)obj).id.equals(this.id) : super.equals(obj);
    }

    private static final int[] STICK_AXES = {
            MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ
    };
    private final float[] stickSample = new float[10];

    private void processJoystickInput(MotionEvent event) {
        InputDevice device = event.getDevice();
        for (int i = 0; i < STICK_AXES.length; ++i) {
            int axis = STICK_AXES[i];
            InputDevice.MotionRange range = device == null ? null : device.getMotionRange(axis, event.getSource());
            stickSample[i] = range == null ? 0f : event.getAxisValue(axis);
            stickSample[i + 4] = range == null ? 0f : range.getFlat();
        }
        if (hasAnalogTriggers) {
            float left = event.getAxisValue(MotionEvent.AXIS_LTRIGGER);
            float right = event.getAxisValue(MotionEvent.AXIS_RTRIGGER);
            stickSample[8] = left == 0 ? event.getAxisValue(MotionEvent.AXIS_BRAKE) : left;
            stickSample[9] = right == 0 ? event.getAxisValue(MotionEvent.AXIS_GAS) : right;
        }
        NativeInput.physical(stickSample, ControlElement.STICK_DEAD_ZONE);
        if (hasAnalogTriggers) {
            triggerLAxis = stickSample[8];
            triggerRAxis = stickSample[9];
            updateTriggers();
        }
        state.thumbLX = stickSample[0];
        state.thumbLY = stickSample[1];
        state.thumbRX = stickSample[2];
        state.thumbRY = stickSample[3];

        // Only a device with a HAT axis reports its D-pad here. Others send KEYCODE_DPAD_* keys,
        // and reading the absent axis as 0 released a held D-pad on every stick movement. The D-pad
        // is also no longer dropped while the left stick is tilted: holding both is legitimate.
        if (hasHat) {
            float axisX = event.getAxisValue(MotionEvent.AXIS_HAT_X);
            float axisY = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            state.dpad[0] = axisY == -1.0f;
            state.dpad[1] = axisX == 1.0f;
            state.dpad[2] = axisY == 1.0f;
            state.dpad[3] = axisX == -1.0f;
        }
    }

    /**
     * Analog triggers follow their axis (their BUTTON_L2/R2 keys, if any, are ignored so the two
     * don't fight); digital ones are 0 / 1 from the key. The "pressed" bit uses a half-way
     * threshold (it used to need exactly 1.0, which some triggers never reach).
     */
    private void updateTriggers() {
        state.triggerL = hasAnalogTriggers ? triggerLAxis : (triggerLKey ? 1f : 0f);
        state.triggerR = hasAnalogTriggers ? triggerRAxis : (triggerRKey ? 1f : 0f);
        state.setPressed(IDX_BUTTON_L2, state.triggerL >= 0.5f);
        state.setPressed(IDX_BUTTON_R2, state.triggerR >= 0.5f);
    }

    public boolean updateStateFromMotionEvent(MotionEvent event) {
        if (isJoystickDevice(event)) {
            probeCaps(event.getDevice());
            // The state is absolute, so only the latest sample of a batched event matters.
            processJoystickInput(event);
            return true;
        }
        return false;
    }

    public boolean updateStateFromKeyEvent(KeyEvent event) {
        boolean pressed = event.getAction() == KeyEvent.ACTION_DOWN;
        int keyCode = event.getKeyCode();
        probeCaps(event.getDevice());
        int buttonIdx = getButtonIdxByKeyCode(keyCode);
        if (buttonIdx != -1) {
            if (buttonIdx == IDX_BUTTON_L2) {
                triggerLKey = pressed;
                updateTriggers();
            } else if (buttonIdx == IDX_BUTTON_R2) {
                triggerRKey = pressed;
                updateTriggers();
            } else
                state.setPressed(buttonIdx, pressed);
            return true;
        }

        // D-pad keys the framework synthesizes from stick movement carry FLAG_FALLBACK: consume
        // them without touching the D-pad (the real D-pad of this device is a HAT or real keys).
        boolean synthetic = (event.getFlags() & KeyEvent.FLAG_FALLBACK) != 0;
        switch (keyCode) {
            case KeyEvent.KEYCODE_DPAD_UP:
                if (!synthetic) state.dpad[0] = pressed;
                return true;
            case KeyEvent.KEYCODE_DPAD_RIGHT:
                if (!synthetic) state.dpad[1] = pressed;
                return true;
            case KeyEvent.KEYCODE_DPAD_DOWN:
                if (!synthetic) state.dpad[2] = pressed;
                return true;
            case KeyEvent.KEYCODE_DPAD_LEFT:
                if (!synthetic) state.dpad[3] = pressed;
                return true;
        }
        return false;
    }

    public static ArrayList<ExternalController> getControllers() {
        return getControllers(false);
    }

    public static ArrayList<ExternalController> getControllers(boolean includeBlocked) {
        int[] deviceIds = InputDevice.getDeviceIds();
        ArrayList<ExternalController> controllers = new ArrayList<>();
        for (int i = deviceIds.length-1; i >= 0; i--) {
            InputDevice device = InputDevice.getDevice(deviceIds[i]);
            if (isControllerCandidate(device) && (includeBlocked || !isBlocked(device.getDescriptor()))) {
                ExternalController controller = new ExternalController();
                controller.setId(device.getDescriptor());
                controller.setName(device.getName());
                controllers.add(controller);
            }
        }
        return controllers;
    }

    public static ExternalController getController(String id) {
        for (ExternalController controller : getControllers()) if (controller.getId().equals(id)) return controller;
        return null;
    }

    public static ExternalController getController(int deviceId) {
        int[] deviceIds = InputDevice.getDeviceIds();
        for (int i = deviceIds.length-1; i >= 0; i--) {
            if (deviceIds[i] == deviceId) {
                InputDevice device = InputDevice.getDevice(deviceIds[i]);
                if (isGameController(device)) {
                    ExternalController controller = new ExternalController();
                    controller.setId(device.getDescriptor());
                    controller.setName(device.getName());
                    controller.deviceId = deviceIds[i];
                    return controller;
                }
            }
        }
        return null;
    }

    public static boolean isGameController(InputDevice device) {
        return isControllerCandidate(device) && !isBlocked(device.getDescriptor());
    }

    private static boolean isControllerCandidate(InputDevice device) {
        if (device == null || device.isVirtual()) return false;
        String name = device.getName();
        if (name != null && name.toLowerCase(java.util.Locale.ROOT).contains("uinput-fpc")) return false;
        boolean gamepad = device.supportsSource(InputDevice.SOURCE_GAMEPAD);
        boolean joystick = device.supportsSource(InputDevice.SOURCE_JOYSTICK)
                && !device.supportsSource(InputDevice.SOURCE_MOUSE);
        if (!gamepad && !joystick) return false;
        if (device.getKeyboardType() != InputDevice.KEYBOARD_TYPE_ALPHABETIC) return true;
        for (InputDevice.MotionRange range : device.getMotionRanges()) {
            if ((range.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) return true;
        }
        for (boolean supported : device.hasKeys(KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B,
                KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y,
                KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_MODE,
                KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1,
                KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2,
                KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR,
                KeyEvent.KEYCODE_BUTTON_1, KeyEvent.KEYCODE_BUTTON_2)) {
            if (supported) return true;
        }
        return false;
    }

    public static boolean isControllerKeyEvent(KeyEvent event) {
        InputDevice device = event.getDevice();
        return !hasBlockedDescriptor(device) && isGamepadEvent(event, device);
    }

    public static boolean isBlockedControllerKeyEvent(KeyEvent event) {
        InputDevice device = event.getDevice();
        return hasBlockedDescriptor(device) && isGamepadEvent(event, device);
    }

    private static boolean hasBlockedDescriptor(InputDevice device) {
        return device != null && isBlocked(device.getDescriptor());
    }

    public static boolean isBlockedControllerMotionEvent(MotionEvent event) {
        return event.isFromSource(InputDevice.SOURCE_JOYSTICK) && hasBlockedDescriptor(event.getDevice());
    }

    private static boolean isGamepadEvent(KeyEvent event, InputDevice device) {
        int key = event.getKeyCode();
        if (KeyEvent.isGamepadButton(key)) return true;

        boolean keyboard = event.isFromSource(InputDevice.SOURCE_KEYBOARD);
        if (!keyboard && (event.isFromSource(InputDevice.SOURCE_GAMEPAD)
                || event.isFromSource(InputDevice.SOURCE_JOYSTICK))) return true;

        boolean navigationKey = key == KeyEvent.KEYCODE_BACK || key == KeyEvent.KEYCODE_HOME
                || (key >= KeyEvent.KEYCODE_DPAD_UP && key <= KeyEvent.KEYCODE_DPAD_CENTER);
        return navigationKey && (event.getFlags() & KeyEvent.FLAG_FALLBACK) == 0
                && isControllerCandidate(device)
                && (device.getKeyboardType() != InputDevice.KEYBOARD_TYPE_ALPHABETIC
                        || (!keyboard && event.isFromSource(InputDevice.SOURCE_DPAD)));
    }

    public static boolean isJoystickDevice(MotionEvent event) {
        return event.isFromSource(InputDevice.SOURCE_JOYSTICK)
                && event.getAction() == MotionEvent.ACTION_MOVE && isGameController(event.getDevice());
    }

    public static int getButtonIdxByKeyCode(int keyCode) {
        switch (keyCode) {
            case KeyEvent.KEYCODE_BUTTON_A:
                return IDX_BUTTON_A;
            case KeyEvent.KEYCODE_BUTTON_B:
                return IDX_BUTTON_B;
            case KeyEvent.KEYCODE_BUTTON_X:
                return IDX_BUTTON_X;
            case KeyEvent.KEYCODE_BUTTON_Y:
                return IDX_BUTTON_Y;
            case KeyEvent.KEYCODE_BUTTON_L1:
                return IDX_BUTTON_L1;
            case KeyEvent.KEYCODE_BUTTON_R1:
                return IDX_BUTTON_R1;
            case KeyEvent.KEYCODE_BUTTON_SELECT:
                return IDX_BUTTON_SELECT;
            case KeyEvent.KEYCODE_BUTTON_START:
                return IDX_BUTTON_START;
            case KeyEvent.KEYCODE_BUTTON_THUMBL:
                return IDX_BUTTON_L3;
            case KeyEvent.KEYCODE_BUTTON_THUMBR:
                return IDX_BUTTON_R3;
            case KeyEvent.KEYCODE_BUTTON_L2:
                return IDX_BUTTON_L2;
            case KeyEvent.KEYCODE_BUTTON_R2:
                return IDX_BUTTON_R2;
            default:
                return -1;
        }
    }

}
