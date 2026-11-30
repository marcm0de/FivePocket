package dev.recompbootstrap.smoke;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/**
 * Fork (okkyun7-cmd, 2026-11-30): the Retroid Pocket Duo (Dragonwing Q7790, Adreno 722 at about 1150 MHz, 8 GB; top screen
 * 5.5-inch 1920x1080 OLED at 120 Hz). Two things, both built on what the app already has:
 *
 *  1. First-run settings (applyDefaults): the Adreno 722 is a much smaller GPU than the Adreno 730 the project measured at about
 *     25 fps, so the 60 fps cap (Max, the default preset) cannot hold. On a Duo whose player has never saved settings, the app saves
 *     the Battery preset once: the game's original 30 fps cap with even pacing (diag-pace-30), 100 % render size, FSR 1. Recorded in
 *     settings/duo-defaults.txt, so it happens once; the player's later choices always stand.
 *  2. Display refresh (refreshFor, used by the game window): a frame cap only paces evenly at a refresh rate that is a multiple of it.
 *     30 and 60 fps go to 60 Hz (half the panel's scan-out work of 120 Hz), 40 and 24 fps stay at 120 Hz (3 and 5 refreshes a
 *     frame; 60 Hz is no multiple of either), no cap or the automatic one keeps the system's choice.
 *
 * Detection (isDuo): the GPU probe's device id 0x43020100 (Adreno 722, TurnipDriver.GPU_PROBE), or Build names "Retroid" with
 * "Duo" and not "Lite" (the Duo Lite is an Adreno 610).
 */
final class DuoProfile {
    private DuoProfile() { }

    static final String RECORD = "settings/duo-defaults.txt";
    static final long ADRENO_722 = 0x43020100L;

    /** True on a Retroid Pocket Duo. filesDir: for the GPU probe line (null: the Build names only). */
    static boolean isDuo(File filesDir, String manufacturer, String model) {
        if (filesDir != null && probeDeviceId(filesDir) == ADRENO_722) return true;
        String m = (manufacturer == null ? "" : manufacturer) + " " + (model == null ? "" : model);
        String lower = m.toLowerCase(java.util.Locale.ROOT);
        return lower.contains("retroid") && lower.contains("duo") && !lower.contains("lite");
    }

    static boolean isDuo(File filesDir) {
        return isDuo(filesDir, android.os.Build.MANUFACTURER, android.os.Build.MODEL);
    }

    /** The device_id of the kept GPU probe line, or -1. */
    static long probeDeviceId(File filesDir) {
        File f = new File(filesDir, TurnipDriver.GPU_PROBE);
        if (!f.isFile() || f.length() > 4096) return -1;
        try {
            String line = new String(java.nio.file.Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8);
            int at = line.indexOf(" device_id=");
            if (at < 0) return -1;
            int start = at + 11, end = start;
            while (end < line.length() && Character.isDigit(line.charAt(end))) ++end;
            return end > start ? Long.parseLong(line.substring(start, end)) : -1;
        } catch (IOException | RuntimeException e) {
            return -1;
        }
    }

    // ---------------------------------------------------------------------------------------------- 1. first-run settings

    /**
     * Saves the Battery preset once on a Duo whose player never saved settings (no settings.json). Returns what it did, for the
     * log. Never throws. Needs the game code in place (SettingsStore saves nothing before it); a start before that tries again.
     */
    static String applyDefaults(File filesDir, boolean duo, Capabilities capabilities, SettingsStore.GameRunning running) {
        try {
            if (!duo) return "not a duo";
            File record = new File(filesDir, RECORD);
            if (record.exists()) return "done before";
            if (new File(filesDir, RuntimeMapping.SETTINGS_JSON).exists()) {
                writeRecord(record, "kept player settings");
                return "kept player settings";
            }
            if (!new File(filesDir, "private-trace").isDirectory() || capabilities == null) return "waiting for the game code";
            if (PerformancePresets.reason(capabilities, PerformancePresets.BATTERY) != null) return "battery preset not in this build";
            if (running.check()) return "not now: the game is running";
            SettingsStore store = new SettingsStore(filesDir, running);
            Settings settings = store.load(capabilities).settings.with(SettingsSchema.PERFORMANCE_PRESET, PerformancePresets.BATTERY);
            SettingsStore.SaveResult saved = store.save(settings, capabilities);
            if (!saved.ok) return "not saved: " + (saved.refusedGameRunning ? "the game is running" : saved.error);
            writeRecord(record, "battery");
            return "battery preset saved";
        } catch (IOException | RuntimeException e) {
            return "not saved: " + e.getClass().getSimpleName();
        }
    }

    /**
     * The app's start and the end of an import: applyDefaults when it can still matter (a Duo without the record), with the app's
     * own capability scan of the installed game code. Off the UI thread. Never throws; logs one line when it did something.
     */
    static void atStart(File filesDir, SettingsStore.GameRunning running) {
        try {
            if (new File(filesDir, RECORD).exists() || !isDuo(filesDir)) return;
            String outcome = applyDefaults(filesDir, true, CapabilityScanner.load(filesDir, SettingsScreen.inputOptionInApp()), running);
            android.util.Log.i(ShipLog.TAG, "DUO_DEFAULTS " + outcome);
        } catch (Exception e) {
            android.util.Log.w(ShipLog.TAG, "DUO_DEFAULTS: " + e.getClass().getSimpleName());
        }
    }

    private static void writeRecord(File record, String what) throws IOException {
        File dir = record.getParentFile();
        if (dir != null && !dir.isDirectory() && !dir.mkdirs()) throw new IOException("no settings folder");
        AtomicFiles.write(record, (what + "\n").getBytes(StandardCharsets.US_ASCII));
    }

    // ---------------------------------------------------------------------------------------------- 2. display refresh

    /** The frame cap the game will run with, from its switch files (RuntimeMapping): 30, 40, 24, 60, or 0 (none / automatic). */
    static int capFps(File filesDir) {
        if (on(filesDir, RuntimeMapping.PACE_AUTO)) return 0;
        if (on(filesDir, RuntimeMapping.PACE_40)) return 40;
        if (on(filesDir, RuntimeMapping.PACE_24)) return 24;
        if (on(filesDir, RuntimeMapping.PACE_30)) return 30;
        if (on(filesDir, RuntimeMapping.LIMIT30) && !on(filesDir, RuntimeMapping.LIMIT60)) return 30;
        return 60;
    }

    private static boolean on(File filesDir, String relative) {
        return new File(filesDir, relative).exists();
    }

    /**
     * The game window (PrivateTraceActivity.onCreate): on a Duo, asks for the display mode at the current resolution whose refresh
     * rate the frame cap paces evenly on (refreshFor). Never throws; logs the choice.
     */
    static void applyRefresh(android.app.Activity activity) {
        try {
            File filesDir = activity.getFilesDir();
            if (!isDuo(filesDir)) return;
            int fps = capFps(filesDir);
            android.view.Display display = activity.getWindowManager().getDefaultDisplay();
            android.view.Display.Mode current = display.getMode();
            android.view.Display.Mode[] modes = display.getSupportedModes();
            java.util.List<android.view.Display.Mode> same = new java.util.ArrayList<android.view.Display.Mode>();
            for (android.view.Display.Mode m : modes) {
                if (m.getPhysicalWidth() == current.getPhysicalWidth() && m.getPhysicalHeight() == current.getPhysicalHeight()) same.add(m);
            }
            float[] rates = new float[same.size()];
            for (int i = 0; i < rates.length; ++i) rates[i] = same.get(i).getRefreshRate();
            float target = refreshFor(fps, rates);
            if (target == 0) {
                android.util.Log.i(ShipLog.TAG, "DUO_REFRESH cap=" + fps + " kept " + current.getRefreshRate() + " Hz");
                return;
            }
            for (android.view.Display.Mode m : same) {
                if (Math.abs(m.getRefreshRate() - target) < 0.5f) {
                    android.view.WindowManager.LayoutParams lp = activity.getWindow().getAttributes();
                    lp.preferredDisplayModeId = m.getModeId();
                    activity.getWindow().setAttributes(lp);
                    android.util.Log.i(ShipLog.TAG, "DUO_REFRESH cap=" + fps + " mode=" + m.getModeId() + " " + m.getRefreshRate() + " Hz");
                    return;
                }
            }
        } catch (RuntimeException e) {
            android.util.Log.w(ShipLog.TAG, "DUO_REFRESH: " + e.getClass().getSimpleName());
        }
    }

    /**
     * The lowest of the panel's rates that is a whole multiple of fps (within 0.5 Hz), or 0 when fps is 0 or none fits. rates: the
     * refresh rates of the display's modes at the current resolution.
     */
    static float refreshFor(int fps, float[] rates) {
        if (fps <= 0 || rates == null) return 0;
        float best = 0;
        for (float r : rates) {
            if (r + 0.5f < fps) continue;
            float n = Math.round(r / fps);
            if (n < 1 || Math.abs(r - n * fps) > 0.5f) continue;
            if (best == 0 || r < best) best = r;
        }
        return best;
    }
}
