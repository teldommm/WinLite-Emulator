package com.winlator.cmod.winhandler;

import android.util.Log;
import android.view.KeyEvent;
import android.view.MotionEvent;

import androidx.preference.PreferenceManager;

import com.winlator.cmod.XServerDisplayActivity;
import com.winlator.cmod.inputcontrols.ControlsProfile;
import com.winlator.cmod.inputcontrols.DirectXInputSlots;
import com.winlator.cmod.inputcontrols.ExternalController;
import com.winlator.cmod.inputcontrols.FakeInputWriter;
import com.winlator.cmod.inputcontrols.GamepadState;
import com.winlator.cmod.widget.InputControlsView;
import com.winlator.cmod.widget.TouchpadView;

import android.content.Context;
import android.content.SharedPreferences;
import android.hardware.input.InputManager;
import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.os.VibrationEffect;
import android.os.Vibrator;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

public class WinHandler {
    static { System.loadLibrary("ludashix11"); }
    private static native long nativeCreate();
    private static native boolean nativeStart(long handle, long display);
    private static native boolean nativeCommand(long handle, byte[] packet, int length);
    private static native void nativeMouse(long handle, int flags, float x, float y, int wheel);
    private static native void nativeEnable(long handle, boolean enabled);
    private static native byte[] nativeTakeProcesses(long handle);
    private static native void nativeCancelProcesses(long handle);
    private static native int nativePoll(long handle, byte[] packet);
    private static native void nativeStop(long handle);
    private static native void nativeDestroy(long handle);

    private long runtime = nativeCreate();
    private boolean started;
    private volatile boolean stopped, paused;
    public static final byte FLAG_INPUT_TYPE_XINPUT = 0x04;
    public static final byte FLAG_INPUT_TYPE_DINPUT = 0x08;
    public static final byte DEFAULT_INPUT_TYPE = FLAG_INPUT_TYPE_XINPUT;
    private final ByteBuffer sendData = ByteBuffer.allocate(64).order(ByteOrder.LITTLE_ENDIAN);
    private final ByteBuffer receiveData = ByteBuffer.allocate(64).order(ByteOrder.LITTLE_ENDIAN);
    private volatile OnGetProcessInfoListener onGetProcessInfoListener;
    private final Map<Integer, ExternalController> controllers = new HashMap<>();
    private final android.util.SparseArray<ExternalController> activeControllers = new android.util.SparseArray<>();
    private final XServerDisplayActivity activity;
    private SharedPreferences preferences;

    private static final int MAX_CONTROLLERS = 4;
    private static final int OSC_DEVICE_ID = -1;
    private FakeInputWriter[] writers = new FakeInputWriter[MAX_CONTROLLERS];
    // Read by the vibration thread as well, so it must tolerate concurrent changes.
    private final Map<Integer, Integer> deviceToSlot = new java.util.concurrent.ConcurrentHashMap<>();
    private Set<Integer> usedSlots = new HashSet<>();
    private String fakeInputBasePath;
    private volatile DirectXInputSlots directXInputSlots;
    private boolean directXInputClosed;
    private static final byte DIRECT_XINPUT_RUMBLE = 14;
    private static final int DIRECT_XINPUT_RUMBLE_TAG = 0x31525857; // WXR1 (little endian)
    // Output is held back until prepareGamepadsForWine() has run.
    private volatile boolean gamepadsReady = false;
    // The one fake pad created before Wine starts. It has no owner yet: the first device that
    // really sends input (physical pad or on-screen pad) takes it over, so the game sees a single
    // pad (pad A) that is the one actually being played, never an idle extra one.
    private int pendingSlot = -1;
    private LocalServerSocket vibrationServer;
    private volatile boolean vibrationRunning = false;
    private boolean[] vibrationEnabledSlots = new boolean[MAX_CONTROLLERS];

    // GamepadMode.NONE: the game gets no gamepad at all — no slot is ever assigned, so no fake
    // evdev node is created and Wine enumerates nothing (touch-controls and physical pads alike).
    private volatile boolean gamepadEnabled = true;

    private int fallbackSlot = -1;

    private final InputManager inputManager;
    private final InputManager.InputDeviceListener inputDeviceListener;

    public WinHandler(XServerDisplayActivity activity) {
        this.activity = activity;
        this.inputManager = (InputManager) activity.getSystemService(Context.INPUT_SERVICE);
        this.inputDeviceListener = new InputManager.InputDeviceListener() {
            @Override
            public void onInputDeviceAdded(int deviceId) {
            }

            @Override
            public void onInputDeviceRemoved(int deviceId) {
                // Drop whatever the pad was holding (buttons, keys/mouse from its bindings) before
                // its slot goes, so nothing stays pressed in the game or comes back on reconnect.
                ExternalController controller = findKnownController(deviceId);
                if (controller != null) {
                    InputControlsView icv = activity.getInputControlsView();
                    if (icv != null) icv.releaseExternalController(controller);
                    controller.resetState();
                }
                releaseSlot(deviceId);
            }

            @Override
            public void onInputDeviceChanged(int deviceId) {
            }
        };
        inputManager.registerInputDeviceListener(inputDeviceListener, null);

        preferences = PreferenceManager.getDefaultSharedPreferences(activity.getBaseContext());

        for (int i = 0; i < MAX_CONTROLLERS; i++) {
            vibrationEnabledSlots[i] = preferences.getBoolean("vibration_slot_" + i, true);
        }
    }

    private boolean sendPacket() {
        boolean ok = runtime != 0 && nativeCommand(runtime, sendData.array(), sendData.position());
        if (!ok) Log.w("WinHandler", "Command queue unavailable");
        return ok;
    }

    public void exec(String command) {
        command = command.trim();
        if (command.isEmpty())
            return;

        String filename;
        String parameters;

        if (command.startsWith("\"") && command.indexOf('"', 1) > 0) {
            // If the command is quoted, extract the quoted part as the filename
            int firstQuote = command.indexOf("\"");
            int lastQuote = command.indexOf('"', 1);
            filename = command.substring(firstQuote + 1, lastQuote);
            if (lastQuote + 1 < command.length()) {
                parameters = command.substring(lastQuote + 1).trim();
            } else {
                parameters = "";
            }
        } else {
            // Standard split when no quotes
            String[] cmdList = command.split(" ", 2);
            filename = cmdList[0];
            if (cmdList.length > 1) {
                parameters = cmdList[1];
            } else {
                parameters = "";
            }
        }

        synchronized (this) {
            byte[] filenameBytes = filename.getBytes();
            byte[] parametersBytes = parameters.getBytes();
            if (filenameBytes.length + parametersBytes.length > 51) {
                Log.w("WinHandler", "EXEC exceeds the guest packet size");
                return;
            }

            sendData.rewind();
            sendData.put(RequestCodes.EXEC);
            sendData.putInt(filenameBytes.length + parametersBytes.length + 8);
            sendData.putInt(filenameBytes.length);
            sendData.putInt(parametersBytes.length);
            sendData.put(filenameBytes);
            sendData.put(parametersBytes);
            sendPacket();
        }
    }

    public void killProcess(final String processName) {
        synchronized (this) {
            sendData.rewind();
            sendData.put(RequestCodes.KILL_PROCESS);
            byte[] bytes = processName.getBytes();
            if (bytes.length > 59) { Log.w("WinHandler", "Process name too long"); return; }
            sendData.putInt(bytes.length);
            sendData.put(bytes);
            sendPacket();
        }
    }

    synchronized void listProcesses(OnGetProcessInfoListener owner) {
        if (owner == null || onGetProcessInfoListener != owner || runtime == 0) return;
        sendData.clear();
        sendData.put(RequestCodes.LIST_PROCESSES).putInt(0);
        // A refresh while a snapshot is outstanding is coalesced by the native inbox.
        nativeCommand(runtime, sendData.array(), sendData.position());
    }

    public void setProcessAffinity(final String processName, final int affinityMask) {
        synchronized (this) {
            byte[] bytes = processName.getBytes();
            if (bytes.length > 50) { Log.w("WinHandler", "Affinity name too long"); return; }
            sendData.rewind();
            sendData.put(RequestCodes.SET_PROCESS_AFFINITY);
            sendData.putInt(9 + bytes.length);
            sendData.putInt(0);
            sendData.putInt(affinityMask);
            sendData.put((byte) bytes.length);
            sendData.put(bytes);
            sendPacket();
        }
    }

    public void setProcessAffinity(final int pid, final int affinityMask) {
        synchronized (this) {
            sendData.rewind();
            sendData.put(RequestCodes.SET_PROCESS_AFFINITY);
            sendData.putInt(9);
            sendData.putInt(pid);
            sendData.putInt(affinityMask);
            sendData.put((byte) 0);
            sendPacket();
        }
    }

    // Touch Mode "Off": every mouse event bound for Windows (relative mouse, stick/button mouse
    // elements, physical mouse) is dropped here. Mirrors XServer.isMouseDisabled().
    private boolean mouseDisabled = false;

    public synchronized void setMouseDisabled(boolean disabled) {
        mouseDisabled = disabled;
        if (runtime != 0) nativeEnable(runtime, !paused && !disabled);
    }

    public synchronized void mouseEvent(int flags, float dx, float dy, int wheelDelta) {
        if (runtime != 0 && !paused && !mouseDisabled) nativeMouse(runtime, flags, dx, dy, wheelDelta);
    }

    public void bringToFront(final String processName) {
        bringToFront(processName, 0);
    }

    public synchronized void bringToFront(final String processName, final long handle) {
        byte[] bytes = processName.getBytes();
        if (bytes.length > 51) { Log.w("WinHandler", "Window name too long"); return; }
        sendData.clear();
        sendData.put(RequestCodes.BRING_TO_FRONT).putInt(bytes.length).put(bytes).putLong(handle);
        sendPacket();
    }

    synchronized void setOnGetProcessInfoListener(OnGetProcessInfoListener listener) {
        if (runtime != 0) nativeCancelProcesses(runtime);
        onGetProcessInfoListener = listener;
    }

    public void setPaused(boolean value) {
        synchronized (this) {
            if (stopped || paused == value) return;
            paused = value;
            if (runtime != 0) nativeEnable(runtime, !paused && !mouseDisabled);
        }
        if (!value) return;
        InputControlsView controls = activity.getInputControlsView();
        if (controls != null) controls.releaseForPause();
        if (activity.getXServer() != null) activity.getXServer().releasePointerButtons();
        for (int index = 0; index < activeControllers.size(); ++index) {
            ExternalController controller = activeControllers.valueAt(index);
            if (controls != null) controls.releaseExternalController(controller);
            controller.resetState();
        }
        activeControllers.clear();
        for (int i = 0; i < MAX_CONTROLLERS; i++) {
            if (writers[i] != null) writers[i].reset();
            triggerVibration(0, 0, 0, i);
        }
        com.winlator.cmod.widget.TouchHaptics.shared(activity).stopAllRumble();
    }

    public void stop() {
        setPaused(true);
        synchronized (this) {
            if (stopped) return;
            stopped = true;
            gamepadsReady = false;
            if (runtime != 0) {
                if (started) nativeStop(runtime);
                else nativeDestroy(runtime);
                runtime = 0;
            }
        }
        closeFakeInputWriter();
    }

    private synchronized void startVibrationListener() {
        if (vibrationRunning || stopped) return;
        try {
            vibrationServer = new LocalServerSocket("winlator_vibration");
        } catch (IOException e) {
            Log.w("WinHandler", "Vibration socket unavailable", e);
            return;
        }
        vibrationRunning = true;
        LocalServerSocket server = vibrationServer;
        new Thread(() -> {
            byte[] bytes = new byte[8];
            ByteBuffer data = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
            while (vibrationRunning) {
                try (LocalSocket client = server.accept()) {
                    client.setSoTimeout(500);
                    new java.io.DataInputStream(client.getInputStream()).readFully(bytes);
                    triggerVibration(data.getShort(0) & 65535, data.getShort(2) & 65535,
                            data.getShort(4) & 65535, data.getShort(6) & 65535);
                } catch (IOException e) {
                    if (vibrationRunning) Log.w("WinHandler", "Vibration read failed", e);
                }
            }
        }, "WinLite-rumble").start();
    }

    private synchronized void triggerVibration(int strong, int weak, int durationMs, int slot) {
        if (!isValidSlot(slot)) return;
        boolean stop = strong <= 0 && weak <= 0;
        if (!stop && (paused || stopped || !vibrationEnabledSlots[slot])) return;

        Integer deviceId = null;
        for (Map.Entry<Integer, Integer> entry : deviceToSlot.entrySet()) {
            if (entry.getValue() == slot) {
                deviceId = entry.getKey();
                break;
            }
        }
        if (deviceId == null) return;

        // On-screen gamepad: the phone vibrates (through TouchHaptics, the vibrator's single
        // owner, so rumble and touch clicks don't cut each other off).
        if (deviceId.equals(OSC_DEVICE_ID)) {
            rumbleOnPhone(slot, strong, weak, durationMs);
            return;
        }

        android.view.InputDevice device = android.view.InputDevice.getDevice(deviceId);
        if (device == null) return;

        Vibrator vibrator = null;
        android.os.VibratorManager vibratorManager = null;
        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.S) {
            vibratorManager = device.getVibratorManager();
            int[] ids = vibratorManager != null ? vibratorManager.getVibratorIds() : new int[0];

            // Dual-motor controller: strong -> first motor, weak -> second.
            if (ids.length > 1) {
                vibrateMotor(vibratorManager.getVibrator(ids[0]), stop ? 0 : strong, durationMs);
                vibrateMotor(vibratorManager.getVibrator(ids[1]), stop ? 0 : weak, durationMs);
                return;
            }
            if (ids.length == 1) vibrator = vibratorManager.getVibrator(ids[0]);
        } else {
            vibrator = device.getVibrator();
        }

        if (vibrator != null && vibrator.hasVibrator()) {
            vibrateMotor(vibrator, stop ? 0 : Math.max(strong, weak), durationMs);
            return;
        }

        // Controller without a motor: one such slot may fall back to the phone, unless the
        // on-screen gamepad already uses it.
        if (!deviceToSlot.containsKey(OSC_DEVICE_ID) && (fallbackSlot == -1 || fallbackSlot == slot)) {
            fallbackSlot = slot;
            rumbleOnPhone(slot, strong, weak, durationMs);
        }
    }

    private void rumbleOnPhone(int slot, int strong, int weak, int durationMs) {
        com.winlator.cmod.widget.TouchHaptics.shared(activity).rumble(slot, strong, weak, durationMs);
    }

    // A controller's own motor (not shared with touch clicks, so a stop can always cancel).
    private void vibrateMotor(Vibrator motor, int magnitude, int durationMs) {
        if (motor == null) return;
        if (magnitude <= 0) {
            motor.cancel();
            return;
        }
        // evdev replay.length 0 = "until stopped"; a 1 ms pulse used to be played instead.
        int duration = durationMs > 0 ? durationMs : 10_000;
        motor.vibrate(VibrationEffect.createOneShot(duration, clampAmplitude(magnitude)));
    }

    private int clampAmplitude(int value) {
        return Math.min(255, Math.max(1, (int) ((value / 65535.0f) * 255)));
    }

    private boolean isValidSlot(int slot) {
        return slot >= 0 && slot < MAX_CONTROLLERS;
    }

    public boolean isVibrationEnabledForSlot(int slot) {
        return isValidSlot(slot) && vibrationEnabledSlots[slot];
    }

    public synchronized void setVibrationEnabledForSlot(int slot, boolean enabled) {
        if (isValidSlot(slot)) {
            if (!enabled) triggerVibration(0, 0, 0, slot);
            vibrationEnabledSlots[slot] = enabled;
            preferences.edit().putBoolean("vibration_slot_" + slot, enabled).apply();
        }
    }

    public int getMaxControllers() {
        return MAX_CONTROLLERS;
    }

    private void handleRequest(byte requestCode) {
        switch (requestCode) {
            case RequestCodes.GET_PROCESS: {
                OnGetProcessInfoListener listener;
                byte[] snapshot;
                synchronized (this) {
                    listener = onGetProcessInfoListener;
                    snapshot = runtime == 0 ? null : nativeTakeProcesses(runtime);
                }
                if (listener != null && snapshot != null) listener.onProcesses(snapshot);
                break;
            }
            case DIRECT_XINPUT_RUMBLE: {
                if (directXInputSlots == null || receiveData.getInt() != DIRECT_XINPUT_RUMBLE_TAG) break;
                int slot = Byte.toUnsignedInt(receiveData.get());
                int strong = Short.toUnsignedInt(receiveData.getShort());
                int weak = Short.toUnsignedInt(receiveData.getShort());
                int duration = Short.toUnsignedInt(receiveData.getShort());
                triggerVibration(strong, weak, Math.min(duration, 3000), slot);
                break;
            }
            default: {
                // Handle any other request codes if needed
                break;
            }
        }
    }

    public synchronized void start(long display) {
        if (started || stopped) return;
        long handle = runtime;
        if (handle == 0 || !nativeStart(handle, display)) {
            nativeDestroy(handle);
            runtime = 0;
            Log.e("WinHandler", "Unable to start loopback transport");
            return;
        }
        try {
            new Thread(() -> {
                try {
                    while (!stopped && nativePoll(handle, receiveData.array()) > 0) {
                        if (stopped) break;
                        receiveData.rewind();
                        try {
                            handleRequest(receiveData.get());
                        } catch (RuntimeException e) {
                            Log.w("WinHandler", "Guest callback failed", e);
                        }
                    }
                } finally {
                    synchronized (WinHandler.this) {
                        if (runtime == handle) runtime = 0;
                        nativeDestroy(handle);
                    }
                }
            }, "WinLite-input").start();
            started = true;
        } catch (RuntimeException | Error failure) {
            runtime = 0;
            nativeDestroy(handle);
            throw failure;
        }
    }

    public void sendGamepadState() {
        if (paused || !gamepadsReady) return;
        final ControlsProfile profile = activity.getInputControlsView().getProfile();
        if (profile == null) {
            releaseSlot(OSC_DEVICE_ID);
            return;
        }

        final GamepadState gamepadState = profile.getGamepadState();
        final boolean useVirtualGamepad = profile.isVirtualGamepad()
                && activity.getInputControlsView().isShowTouchscreenControls();

        if (useVirtualGamepad) {
            // Idle on-screen pad: don't create or claim a pad for it, or it would take pad A away
            // from a physical controller that is the one being played.
            if (!deviceToSlot.containsKey(OSC_DEVICE_ID) && gamepadState.isNeutral()) return;
            int slot = assignSlot(OSC_DEVICE_ID);
            if (slot >= 0 && writers[slot] != null) {
                writers[slot].writeGamepadState(gamepadState);
            }
        } else {
            releaseSlot(OSC_DEVICE_ID);
        }

    }

    /**
     * Writes the controller's state to its slot. The controller is the one instance per device
     * (the profile's when the profile has it, see getController), so raw input and the bindings'
     * output are merged here: unbound inputs pass through, bound ones are replaced.
     */
    public void sendGamepadState(ExternalController controller) {
        if (controller == null || stopped || paused || !gamepadsReady)
            return;

        activeControllers.put(controller.getDeviceId(), controller);
        GamepadState output = controller.buildOutputState();
        // A pad that only reports idle state (a duplicate input node of the same hardware, stick
        // noise) must not create or claim a pad of its own.
        if (!deviceToSlot.containsKey(controller.getDeviceId()) && output.isNeutral()) return;

        int slot = assignSlot(controller.getDeviceId());
        if (slot >= 0 && writers[slot] != null) {
            InputControlsView controlsView = activity.getInputControlsView();
            TouchpadView touchpad = controlsView != null ? controlsView.getTouchpadView() : null;
            float cursorSpeed = touchpad != null ? touchpad.getSensitivity() : 1f;
            writers[slot].writeGamepadState(output, cursorSpeed);
        }
    }

    /**
     * UI thread, before the guest starts: if a pad is connected (or the on-screen pad is shown),
     * creates exactly ONE fake device so Wine finds a pad when it enumerates /dev/input, then
     * opens the gate. The device is not bound to anyone: the first source that really sends input
     * takes it (see assignSlot), so the game always gets one pad and the played source owns it.
     */
    public void prepareGamepadsForWine() {
        if (stopped) return;
        try {
            if (gamepadEnabled && hasGamepadSource()) reservePendingSlot();
        } finally {
            gamepadsReady = !stopped;
        }
    }

    private boolean hasGamepadSource() {
        for (int id : android.view.InputDevice.getDeviceIds()) {
            android.view.InputDevice device = android.view.InputDevice.getDevice(id);
            if (device != null && ExternalController.isGameController(device)) return true;
        }
        InputControlsView icv = activity.getInputControlsView();
        ControlsProfile profile = icv != null ? icv.getProfile() : null;
        if (profile == null) return false;
        profile.prepareGamepad();
        return profile.isVirtualGamepad() && icv.isShowTouchscreenControls();
    }

    private void reservePendingSlot() {
        if (pendingSlot >= 0) return;
        for (int slot = 0; slot < MAX_CONTROLLERS; slot++) {
            if (!usedSlots.contains(slot)) {
                usedSlots.add(slot);
                pendingSlot = slot;
                ensureWriter(slot);
                Log.d("WinHandler", "Reserved slot " + slot + " for the first active pad");
                return;
            }
        }
    }

    private void ensureWriter(int slot) {
        if (fakeInputBasePath != null && writers[slot] == null) {
            writers[slot] = new FakeInputWriter(fakeInputBasePath, slot, directXInputSlots);
        }
    }

    private int assignSlot(int deviceId) {
        if (!gamepadEnabled) return -1;
        Integer existing = deviceToSlot.get(deviceId);
        if (existing != null)
            return existing;

        // The pad that was created before Wine started goes to the first device that is played.
        if (pendingSlot >= 0) {
            int slot = pendingSlot;
            pendingSlot = -1;
            deviceToSlot.put(deviceId, slot);
            ensureWriter(slot);
            Log.d("WinHandler", "Assigned device " + deviceId + " to reserved slot " + slot);
            return slot;
        }

        for (int slot = 0; slot < MAX_CONTROLLERS; slot++) {
            if (!usedSlots.contains(slot)) {
                usedSlots.add(slot);
                deviceToSlot.put(deviceId, slot);
                ensureWriter(slot);
                Log.d("WinHandler", "Assigned device " + deviceId + " to slot " + slot);
                return slot;
            }
        }
        Log.w("WinHandler", "No slots available for device " + deviceId);
        return -1;
    }

    private synchronized void releaseSlot(int deviceId) {
        controllers.remove(deviceId);
        activeControllers.remove(deviceId);
        Integer previous = deviceToSlot.get(deviceId);
        if (previous != null) triggerVibration(0, 0, 0, previous);
        Integer slot = deviceToSlot.remove(deviceId);
        if (slot != null) {
            com.winlator.cmod.widget.TouchHaptics.shared(activity).stopRumble(slot);
            if (fallbackSlot == slot) fallbackSlot = -1;
            if (writers[slot] != null) {
                writers[slot].destroy();
                writers[slot] = null;
            }
            usedSlots.remove(slot);
            Log.d("WinHandler", "Device " + deviceId + " disconnected (or OSC disabled). Slot released: " + slot);
        }
    }

    /** False for GamepadMode.NONE. Set before the guest starts. */
    public void setGamepadEnabled(boolean enabled) {
        gamepadEnabled = enabled;
        Log.d("WinHandler", "Gamepad output " + (enabled ? "enabled" : "disabled (Gamepad API: none)"));
    }

    public synchronized void setDirectXInputSlots(DirectXInputSlots slots) {
        if (directXInputClosed) {
            if (slots != null) slots.close();
            return;
        }
        directXInputSlots = slots;
    }

    public synchronized void closeDirectXInputSlots() {
        directXInputClosed = true;
        DirectXInputSlots slots = directXInputSlots;
        directXInputSlots = null;
        if (slots != null) slots.close();
    }

    public void setFakeInputPath(String fakeInputPath) {
        if (fakeInputPath != null && !fakeInputPath.isEmpty()) {
            this.fakeInputBasePath = fakeInputPath;
            Log.d("WinHandler", "FakeInputWriter base path set: " + fakeInputPath);
            startVibrationListener();
        }
    }

    public void closeFakeInputWriter() {
        if (inputManager != null && inputDeviceListener != null) {
            inputManager.unregisterInputDeviceListener(inputDeviceListener);
        }
        for (int i = 0; i < MAX_CONTROLLERS; i++) {
            if (writers[i] != null) {
                triggerVibration(0, 0, 0, i);
                writers[i].destroy();
                writers[i] = null;
            }
        }
        closeDirectXInputSlots();
        deviceToSlot.clear();
        usedSlots.clear();
        pendingSlot = -1;
        controllers.clear();
        activeControllers.clear();
        fallbackSlot = -1;
        com.winlator.cmod.widget.TouchHaptics.shared(activity).stopAllRumble();

        vibrationRunning = false;
        if (vibrationServer != null) {
            try {
                vibrationServer.close();
            } catch (IOException e) {
            }
            vibrationServer = null;
        }
    }

    /**
     * The single ExternalController for a device: the active profile's instance if the profile has
     * one for it (so raw state and remapped state live in the same object), otherwise a cached
     * plain one. Two separate instances used to exist, and the plain one sent its never-filled
     * remappedState, i.e. zeros, whenever the profile had a binding for the pad.
     */
    private ExternalController getController(int deviceId) {
        InputControlsView icv = activity.getInputControlsView();
        ControlsProfile profile = icv != null ? icv.getProfile() : null;
        if (profile != null) {
            ExternalController profileController = profile.getController(deviceId);
            if (profileController != null) {
                activeControllers.put(deviceId, profileController);
                return profileController;
            }
        }
        ExternalController controller = controllers.get(deviceId);
        if (controller == null) {
            controller = ExternalController.getController(deviceId);
            if (controller != null) controllers.put(deviceId, controller);
        }
        if (controller != null) activeControllers.put(deviceId, controller);
        return controller;
    }

    /** Lookup without creating anything (the device may already be gone). */
    private ExternalController findKnownController(int deviceId) {
        InputControlsView icv = activity.getInputControlsView();
        ControlsProfile profile = icv != null ? icv.getProfile() : null;
        if (profile != null) {
            ExternalController profileController = profile.getController(deviceId);
            if (profileController != null) return profileController;
        }
        return controllers.get(deviceId);
    }

    public boolean onGenericMotionEvent(MotionEvent event) {
        if (paused || stopped || !ExternalController.isJoystickDevice(event)) return false;
        ExternalController controller = getController(event.getDeviceId());
        if (controller == null || !controller.updateStateFromMotionEvent(event)) return false;

        // Bindings first (they fill remappedState / drive keys and the mouse), then one write.
        InputControlsView icv = activity.getInputControlsView();
        if (icv != null) icv.processExternalControllerMotion(controller);
        sendGamepadState(controller);
        return true;
    }

    public boolean onKeyEvent(KeyEvent event) {
        if (paused || stopped || !ExternalController.isControllerKeyEvent(event)) return false;
        boolean handled = false;
        ExternalController controller = getController(event.getDeviceId());

        if (controller != null && event.getRepeatCount() == 0) {
            int action = event.getAction();

            if (action == KeyEvent.ACTION_DOWN) {
                handled = controller.updateStateFromKeyEvent(event);
            } else if (action == KeyEvent.ACTION_UP) {
                handled = controller.updateStateFromKeyEvent(event);
            }

            if (handled)
                sendGamepadState(controller);
        }
        return handled;
    }
}
