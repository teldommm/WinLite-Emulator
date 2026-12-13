package com.winlator.cmod.xenvironment.components;

import android.content.Context;
import android.util.Log;

import com.winlator.cmod.core.EnvVars;
import com.winlator.cmod.core.Sha256Util;
import com.winlator.cmod.core.FileUtils;
import com.winlator.cmod.core.ProcessHelper;
import com.winlator.cmod.core.TarCompressorUtils;
import com.winlator.cmod.xconnector.UnixSocketConfig;
import com.winlator.cmod.xenvironment.EnvironmentComponent;

import java.io.File;
import java.io.IOException;

public class PulseAudioComponent extends EnvironmentComponent {
    private static final String TAG = "PulseAudioComponent";
    private static final String RUNTIME_NAME = "pulseaudio-oboe";
    private static final String ASSET_NAME = "pulseaudio.tzst";
    private static final String[] REQUIRED_FILES = {
            "pulseaudio", "pactl", "libltdl.so", "libsndfile.so", "libpulse.so",
            "libpulsecommon-17.0.so", "libpulsecore-17.0.so", "libpulse-simple.so",
            "libOpenSLES.so", "libtermux-platform-ns.so", "libc++_shared.so",
            "modules/libprotocol-native.so", "modules/module-native-protocol-unix.so",
            "modules/module-oboe-sink.so"
    };
    private static final int PACTL_TIMEOUT_MS = 2000;

    private final UnixSocketConfig socketConfig;
    private final EnvVars guestEnv;
    private static int pid = -1;
    private static final Object lock = new Object();
    private boolean suspended = false;

    public PulseAudioComponent(UnixSocketConfig socketConfig, EnvVars guestEnv) {
        this.socketConfig = socketConfig;
        this.guestEnv = guestEnv;
    }

    @Override
    public void start() {
        synchronized (lock) {
            stop();
            // The static pid is lost when the app process dies, so a daemon from an earlier
            // session can outlive it and keep its AAudio stream open. Clear those out first.
            File filesDir = environment.getContext().getFilesDir();
            killStaleDaemons(filesDir);
            FileUtils.delete(new File(filesDir, "pulseaudio-gn"));
            FileUtils.delete(new File(filesDir, "pulseaudio"));
            pid = execPulseAudio();
            suspended = false;
        }
    }

    @Override
    public void stop() {
        synchronized (lock) {
            if (pid != -1) {
                ProcessHelper.daemon(pid, new File(getWorkingDir(), "pulseaudio"), true);
                pid = -1;
            }
            suspended = false;
        }
    }

    // Activity went to the background: the Wine processes are SIGSTOPped, but the daemon is not
    // one of them and would keep its AAudio stream running. Suspending the sink makes
    // module-oboe-sink stop the device stream; resume restarts it. Runs pactl, so callers keep
    // this off the UI thread.
    public void suspend() {
        synchronized (lock) {
            if (suspended || !isDaemonAlive()) return;
            suspended = execPactl("suspend-sink", "@DEFAULT_SINK@", "1");
        }
    }

    public void resume() {
        synchronized (lock) {
            if (!suspended) return;
            suspended = false;
            if (isDaemonAlive()) {
                execPactl("suspend-sink", "@DEFAULT_SINK@", "0");
            }
            else {
                // Killed while in the background; default.pa recreates the sink.
                Log.w(TAG, "PulseAudio daemon died in background, restarting");
                start();
            }
        }
    }

    private boolean isDaemonAlive() {
        return pid != -1 && ProcessHelper.daemon(pid, new File(getWorkingDir(), "pulseaudio"), false);
    }

    private File getWorkingDir() {
        return new File(environment.getContext().getFilesDir(), RUNTIME_NAME);
    }

    private void killStaleDaemons(File filesDir) {
        boolean killed = ProcessHelper.daemon(0, new File(getWorkingDir(), "pulseaudio"), true);
        killed |= ProcessHelper.daemon(0, new File(filesDir, "pulseaudio-gn/libpulseaudio.so"), true);
        if (killed) {
            try {
                Thread.sleep(200);
            }
            catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }
    }

    private EnvVars runtimeEnv(File workingDir) {
        EnvVars env = new EnvVars();
        env.put("LD_LIBRARY_PATH", new File(workingDir, "modules") + ":" + workingDir.getAbsolutePath());
        env.put("HOME", workingDir);
        env.put("TMPDIR", environment.getTmpDir());
        env.put("PULSE_SERVER", "unix:" + socketConfig.path);
        if (guestEnv.has("PULSE_LATENCY_MSEC")) {
            env.put("PULSE_LATENCY_MSEC", guestEnv.get("PULSE_LATENCY_MSEC"));
        }
        return env;
    }

    private boolean execPactl(String... args) {
        File workingDir = getWorkingDir();
        String[] command = new String[args.length + 1];
        command[0] = new File(workingDir, "pactl").getAbsolutePath();
        System.arraycopy(args, 0, command, 1, args.length);

        try {
            int status = ProcessHelper.runTimed(command, runtimeEnv(workingDir).toStringArray(),
                    workingDir, PACTL_TIMEOUT_MS);
            if (status == 0) return true;
            Log.w(TAG, status < 0 ? "pactl timed out" : "pactl exited with " + status);
        } catch (IOException error) {
            Log.w(TAG, "pactl failed", error);
        }
        return false;
    }

    private static boolean runtimeReady(File directory) {
        for (String name : REQUIRED_FILES) {
            File file = new File(directory, name);
            if (!file.isFile() || file.length() == 0) return false;
        }
        return new File(directory, "pulseaudio").canExecute() && new File(directory, "pactl").canExecute();
    }

    private static void install(Context context, File directory) {
        try {
            byte[] digest = Sha256Util.calculate(context, ASSET_NAME);
            File marker = new File(directory, ".runtime.sha256sum");
            if (runtimeReady(directory) && Sha256Util.matches(marker, digest)) return;
            FileUtils.delete(directory);
            if (!directory.mkdirs() && !directory.isDirectory()) {
                throw new IOException("Cannot create PulseAudio runtime");
            }
            if (!TarCompressorUtils.extract(TarCompressorUtils.Type.ZSTD, context, ASSET_NAME, directory)
                    || !runtimeReady(directory)) {
                throw new IOException("Incomplete PulseAudio runtime");
            }
            Sha256Util.write(marker, digest);
        } catch (IOException error) {
            throw new IllegalStateException("Unable to install PulseAudio 17", error);
        }
    }

    private int execPulseAudio() {
        File workingDir = getWorkingDir();
        install(environment.getContext(), workingDir);

        String api = "1".equals(guestEnv.get("PULSEAUDIO_API")) ? "1" : "0";
        File configFile = new File(workingDir, "default.pa");
        if (!FileUtils.writeString(configFile, String.join("\n",
                "load-module module-native-protocol-unix auth-anonymous=1 auth-cookie-enabled=0 socket=\"" + socketConfig.path + "\"",
                "load-module module-oboe-sink api=" + api,
                "set-default-sink OboeSink"))) {
            throw new IllegalStateException("Unable to write PulseAudio configuration");
        }

        String command = new File(workingDir, "pulseaudio").getAbsolutePath();
        command += " --system=false --disable-shm=true --fail=true";
        command += " -n --file=default.pa --dl-search-path=" + new File(workingDir, "modules");
        command += " --daemonize=false --use-pid-file=false --exit-idle-time=-1";
        return ProcessHelper.exec(command, runtimeEnv(workingDir).toStringArray(), workingDir);
    }
}
