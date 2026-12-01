package dev.recompbootstrap.smoke;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Fork (okkyun7-cmd, 2026-11-30): the Graphics driver row (Settings > Performance) and the player's own Turnip driver. Pure Java
 * (java.io only): the setting's words, the import of an AdrenoTools driver .zip and what the last start used.
 *
 * The row writes settings/gpu-driver.txt (RuntimeMapping APP_FILES): "system", "bundled" or "custom"; Automatic is no file. The
 * game window's loader reads it when the game starts (debug/cpp/turnip_choice.h); a change applies at the next start.
 *
 * A on the row imports a driver .zip, the package every Turnip build ships as (turnip_builder.sh: meta.json and the library its
 * "libraryName" names, e.g. Turnip-Duo-v7.5.zip from okkyun7-cmd/turnip-adreno722-duo). The library is checked (a 64-bit ARM ELF
 * shared object, at most MAX_LIBRARY_BYTES) and copied to files/turnip/custom/libvulkan_freedreno.so, with meta.json beside it;
 * the import selects it ("custom") only when the player saves the row.
 *
 * The loader leaves files/turnip/last-start.txt ("turnip custom setting-custom") at every start, and files/turnip/failed.txt when a
 * start with Turnip never got past its first seconds; that source then falls back to the system driver until a save or an import
 * clears failed.txt.
 */
final class TurnipDriver {
    private TurnipDriver() { }

    static final String FILE = "settings/gpu-driver.txt";
    static final String DIR = "turnip";
    static final String CUSTOM_DIR = DIR + "/custom";
    static final String LIBRARY = "libvulkan_freedreno.so";
    static final String META = "meta.json";
    static final String FAILED = DIR + "/failed.txt";
    static final String LAST = DIR + "/last-start.txt";
    /** GpuCheck's probe line, kept for the loader's Adreno 722 test (the system driver's device id and name). */
    static final String GPU_PROBE = DIR + "/gpu-probe.txt";

    static final int AUTO = 0, SYSTEM = 1, BUNDLED = 2, CUSTOM = 3;
    static final String[] IDS = {"auto", "system", "bundled", "custom"};
    static final String[] LABELS = {"Automatic (default)", "System (Qualcomm)", "Built-in Turnip", "Your Turnip driver"};

    // ------------------------------------------------------- Turnip rendering (Settings > Performance, the row after Graphics driver)
    /** One word read by the loader before it opens a Turnip driver (debug/cpp/turnip_probe.h applyEnvironment); default = no file. */
    static final String RENDER_FILE = "settings/turnip-render.txt";
    static final int RENDER_DEFAULT = 0, RENDER_BANDWIDTH = 1, RENDER_GMEM = 2, RENDER_SYSMEM = 3;
    static final String[] RENDER_IDS = {"default", "bandwidth", "gmem", "sysmem"};
    static final String[] RENDER_LABELS = {"Driver default", "Tiled when it saves memory traffic", "Always tiled (GMEM)",
            "Always direct (sysmem)"};
    static final String[] RENDER_HINTS = {
            "What the driver picks itself (with -mixed: its per-pass rule and the tile cap below). Recommended.",
            "Mesa's usual rule: each pass is drawn in on-chip tiles when that moves less memory. Turnip only.",
            "Every pass in on-chip tiles; overrides -mixed's per-pass rule and tile cap. For testing.",
            "Every pass straight to memory; overrides -mixed's per-pass rule and tile cap. For testing."};

    static int parseRender(byte[] content) {
        if (content == null) return RENDER_DEFAULT;
        String word = new String(content, StandardCharsets.US_ASCII).trim();
        for (int i = 1; i < RENDER_IDS.length; ++i) if (RENDER_IDS[i].equals(word)) return i;
        return RENDER_DEFAULT;
    }

    static byte[] renderContent(int value) {
        if (value <= RENDER_DEFAULT || value >= RENDER_IDS.length) return null;
        return (RENDER_IDS[value] + "\n").getBytes(StandardCharsets.US_ASCII);
    }

    // ------------------------------------------------------- Turnip -mixed tuning (Settings > Performance)
    static final String LRZ_FILE = "settings/turnip-lrz.txt";
    static final int LRZ_OFF = 0, LRZ_ON = 1;
    static final String[] LRZ_IDS = {"off", "on"};
    static final String[] LRZ_LABELS = {"Off (default)", "On (TU_Z_MIXED_LRZ=1)"};
    static final String[] LRZ_HINTS = {
            "Standard LRZ behaviour in -mixed.",
            "Keep LRZ in more sysmem passes (-mixed v7.12+). Turn off if geometry goes missing."};

    static int parseLrz(byte[] content) {
        if (content == null) return LRZ_OFF;
        return "on".equals(new String(content, StandardCharsets.US_ASCII).trim()) ? LRZ_ON : LRZ_OFF;
    }

    static byte[] lrzContent(int value) {
        return value == LRZ_ON ? "on\n".getBytes(StandardCharsets.US_ASCII) : null;
    }

    static final String TILES_FILE = "settings/turnip-tiles.txt";
    static final int TILES_DEFAULT = 0, TILES_20 = 1, TILES_32 = 2, TILES_40 = 3;
    static final String[] TILES_IDS = {"default", "20", "32", "40"};
    static final String[] TILES_LABELS = {"Default (25)", "20 tiles", "32 tiles", "40 tiles"};
    static final String[] TILES_HINTS = {
            "Driver default: passes with 25+ tiles go to sysmem (-mixed).",
            "Send passes with 20+ tiles to sysmem (-mixed).",
            "Allow up to 31 tiles in GMEM before falling back to sysmem (-mixed).",
            "Allow up to 39 tiles in GMEM before falling back to sysmem (-mixed)."};

    static int parseTiles(byte[] content) {
        if (content == null) return TILES_DEFAULT;
        String word = new String(content, StandardCharsets.US_ASCII).trim();
        for (int i = 1; i < TILES_IDS.length; ++i) if (TILES_IDS[i].equals(word)) return i;
        return TILES_DEFAULT;
    }

    static byte[] tilesContent(int value) {
        if (value <= TILES_DEFAULT || value >= TILES_IDS.length) return null;
        return (TILES_IDS[value] + "\n").getBytes(StandardCharsets.US_ASCII);
    }

    static final String TEXFAST_FILE = "settings/turnip-texfast.txt";
    static final int TEXFAST_DEFAULT = 0, TEXFAST_OFF = 1, TEXFAST_LIGHT = 2, TEXFAST_STRONG = 3;
    static final String[] TEXFAST_IDS = {"default", "off", "light", "strong"};
    static final String[] TEXFAST_LABELS = {"Driver default (+0.45)", "Off (full quality)", "Light (+0.25)", "Strong (+0.60)"};
    static final String[] TEXFAST_HINTS = {
            "Turnip Duo default: aniso off, nearest mip, +0.45 LOD bias.",
            "Disable texfast (TU_Z_TEXFAST=0): full texture filtering quality.",
            "Lighter LOD bias (+0.25, TU_Z_LODBIAS=25): sharper distant textures.",
            "Stronger LOD bias (+0.60, TU_Z_LODBIAS=60): less texture bandwidth."};

    static int parseTexfast(byte[] content) {
        if (content == null) return TEXFAST_DEFAULT;
        String word = new String(content, StandardCharsets.US_ASCII).trim();
        for (int i = 1; i < TEXFAST_IDS.length; ++i) if (TEXFAST_IDS[i].equals(word)) return i;
        return TEXFAST_DEFAULT;
    }

    static byte[] texfastContent(int value) {
        if (value <= TEXFAST_DEFAULT || value >= TEXFAST_IDS.length) return null;
        return (TEXFAST_IDS[value] + "\n").getBytes(StandardCharsets.US_ASCII);
    }

    static final long MAX_LIBRARY_BYTES = 96L << 20, MAX_META_BYTES = 16 << 10;
    static final int MAX_ENTRIES = 64;

    static final String HINT_AUTO = "Turnip on the Retroid Pocket Duo (Adreno 722) when a driver is there, else the system driver.";
    static final String HINT_SYSTEM = "The phone's own Qualcomm driver.";
    static final String HINT_BUNDLED = "The Turnip driver inside this app. Applies at the next start.";
    static final String HINT_CUSTOM = "The driver you imported with A on this row. Applies at the next start.";
    static final String TEXT_IMPORTING = "Importing the driver…";
    static final String TEXT_GAME_RUNNING = "Stop the game first: it uses the graphics driver while it runs.";
    static final String TEXT_SELECT = " Choose “Your Turnip driver” and save to use it.";

    /** The row's value from the file's content (null: no file = Automatic). */
    static int parse(byte[] content) {
        if (content == null) return AUTO;
        String word = new String(content, StandardCharsets.US_ASCII).trim();
        for (int i = 1; i < IDS.length; ++i) if (IDS[i].equals(word)) return i;
        return AUTO;
    }

    /** The file's content for the row's value (Automatic: no file). */
    static byte[] content(int value) {
        if (value <= AUTO || value >= IDS.length) return null;
        return (IDS[value] + "\n").getBytes(StandardCharsets.US_ASCII);
    }

    static String hint(int value) {
        switch (value) {
            case SYSTEM: return HINT_SYSTEM;
            case BUNDLED: return HINT_BUNDLED;
            case CUSTOM: return HINT_CUSTOM;
            default: return HINT_AUTO;
        }
    }

    // ------------------------------------------------------------------------------------------------- what the loader left

    /** The imported driver's name (its meta.json "name", else "imported"), or null when none is imported. */
    static String customName(File filesDir) {
        File dir = new File(filesDir, CUSTOM_DIR);
        if (!new File(dir, LIBRARY).isFile()) return null;
        String name = metaString(read(new File(dir, META), MAX_META_BYTES), "name");
        return name == null || name.isEmpty() ? "imported" : name;
    }

    /** One line for the row's help: a fallback after a failed start, else the driver the last start used, and the imported driver. */
    static String status(File filesDir) {
        byte[] failed = read(new File(filesDir, FAILED), 64);
        if (failed != null) {
            boolean custom = new String(failed, StandardCharsets.US_ASCII).trim().startsWith("custom");
            return (custom ? "Your" : "Built-in") + " Turnip stopped a start early: the system driver is used. Save to try again.";
        }
        StringBuilder out = new StringBuilder();
        byte[] last = read(new File(filesDir, LAST), 256);
        if (last != null) {
            String[] w = new String(last, StandardCharsets.US_ASCII).trim().split("\\s+");
            if (w[0].equals("turnip")) out.append("Last start: ").append(w.length > 1 && w[1].equals("custom") ? "your Turnip" : "built-in Turnip").append('.');
            else if (w[0].equals("system")) {
                String why = w.length > 2 ? w[2] : "";
                if (why.equals("game-code-has-no-driver-hook")) return "Last start: system driver. This game code cannot switch drivers: build it with the 1.3.0 builder.";
                if (why.equals("driver-not-opened") || why.equals("hook-too-late")) out.append("Last start: system driver (Turnip could not be opened).");
                else if (why.endsWith("-missing")) out.append("Last start: system driver (no Turnip driver to use).");
                else out.append("Last start: system driver.");
            }
        }
        String custom = customName(filesDir);
        if (custom != null) out.append(out.length() > 0 ? " " : "").append("Imported: ").append(custom).append('.');
        return out.length() == 0 ? null : out.toString();
    }

    /** The row's help line, read off the UI thread when the Settings tab loads (null: the row's own sentence). */
    private static volatile String status;
    static final int STATUS_MAX = 100;

    static void refreshStatus(File filesDir) {
        String s = filesDir == null ? null : status(filesDir);
        status = s != null && s.length() > STATUS_MAX ? s.substring(0, STATUS_MAX - 1) + "\u2026" : s;
    }

    static String statusLine() {
        return status;
    }

    /** A save or an import gives the driver another chance (the loader's fallback). */
    static void clearFailed(File filesDir) {
        //noinspection ResultOfMethodCallIgnored
        new File(filesDir, FAILED).delete();
    }

    /** The launcher's GPU probe line, for the loader (only a line that names a device is kept). */
    static void keepProbe(File filesDir, String line) {
        if (filesDir == null || line == null || !line.startsWith(GpuSupport.PREFIX) || !line.contains(" device_id=")) return;
        try {
            File dir = new File(filesDir, DIR);
            if (!dir.isDirectory() && !dir.mkdirs()) return;
            AtomicFiles.write(new File(filesDir, GPU_PROBE), (line.trim() + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException | RuntimeException ignored) {
            // the loader then decides by the kernel's GPU model and the SoC name
        }
    }

    // ------------------------------------------------------------------------------------------------------------ the import

    static final class Result {
        final boolean ok;
        final String sentence;
        final String name;
        Result(boolean ok, String sentence, String name) { this.ok = ok; this.sentence = sentence; this.name = name; }
    }

    /**
     * Copies the driver out of the zip into files/turnip/custom (replacing an earlier import only when the new one is complete).
     * Never throws for a bad package: the Result says what was wrong.
     */
    static Result importZip(File filesDir, InputStream raw) {
        File dir = new File(filesDir, DIR);
        File staging = new File(dir, "custom.new");
        File target = new File(filesDir, CUSTOM_DIR);
        try {
            if (!dir.isDirectory() && !dir.mkdirs()) return fail("its folder could not be made");
            deleteTree(staging);
            if (!staging.mkdirs()) return fail("its folder could not be made");
            byte[] meta = null;
            File library = null;
            String libraryEntry = null;
            int entries = 0;
            ZipInputStream zip = new ZipInputStream(raw);
            try {
                for (ZipEntry e = zip.getNextEntry(); e != null; e = zip.getNextEntry()) {
                    if (++entries > MAX_ENTRIES) return fail("the .zip holds too many files");
                    if (e.isDirectory()) continue;
                    String name = e.getName().replace('\\', '/');
                    String base = name.substring(name.lastIndexOf('/') + 1);
                    if (base.equals(META) && meta == null) {
                        meta = readLimited(zip, MAX_META_BYTES);
                        if (meta == null) return fail("its meta.json is too large");
                    } else if (base.endsWith(".so") && !base.contains("..")) {
                        // every library is staged under its own name; the one meta.json names is chosen afterwards
                        File out = new File(staging, base);
                        if (!copyLimited(zip, out, MAX_LIBRARY_BYTES)) return fail(base + " is larger than " + (MAX_LIBRARY_BYTES >> 20) + " MB");
                        if (library == null || base.equals(LIBRARY)) { library = out; libraryEntry = base; }
                    }
                }
            } finally {
                zip.close();
            }
            String named = metaString(meta, "libraryName");
            if (named != null && !named.isEmpty()) {
                File chosen = new File(staging, named.substring(named.lastIndexOf('/') + 1));
                if (!chosen.isFile()) return fail("its meta.json names " + named + ", which is not in the .zip");
                library = chosen; libraryEntry = chosen.getName();
            }
            if (library == null) return fail("no driver library (.so) is in the .zip");
            String why = elfProblem(library);
            if (why != null) return fail(libraryEntry + " " + why);
            // only the chosen library stays, under the name the loader opens
            File[] staged = staging.listFiles();
            if (staged != null) for (File f : staged) if (!f.equals(library)) deleteTree(f);
            File renamed = new File(staging, LIBRARY);
            if (!library.equals(renamed) && !library.renameTo(renamed)) return fail("it could not be renamed");
            if (meta != null) AtomicFiles.write(new File(staging, META), meta);
            deleteTree(target);
            if (!staging.renameTo(target)) return fail("it could not be moved into place");
            clearFailed(filesDir);
            String name = metaString(meta, "name");
            if (name == null || name.isEmpty()) name = libraryEntry;
            return new Result(true, "Driver imported: " + name + ".", name);
        } catch (IOException | RuntimeException e) {
            return fail(e.getMessage() == null ? e.getClass().getSimpleName() : e.getMessage());
        } finally {
            deleteTree(staging);
        }
    }

    private static Result fail(String why) {
        return new Result(false, "The driver could not be imported: " + why + ".", null);
    }

    /** null for a 64-bit little-endian ARM (EM_AARCH64) ELF shared object; else what it is not. */
    static String elfProblem(File f) {
        byte[] h = read(f, 64, true);
        if (h == null || h.length < 20) return "is not a library";
        if (h[0] != 0x7f || h[1] != 'E' || h[2] != 'L' || h[3] != 'F') return "is not an ELF library";
        if (h[4] != 2 || h[5] != 1) return "is not a 64-bit library";
        int type = (h[16] & 0xff) | (h[17] & 0xff) << 8;
        int machine = (h[18] & 0xff) | (h[19] & 0xff) << 8;
        if (type != 3) return "is not a shared library";
        if (machine != 183) return "is not built for 64-bit ARM";
        return null;
    }

    /** A top-level string member of a small JSON object, or null. */
    static String metaString(byte[] json, String key) {
        if (json == null) return null;
        try {
            Object parsed = JsonLite.parse(new String(json, StandardCharsets.UTF_8), (int) MAX_META_BYTES);
            if (!(parsed instanceof Map)) return null;
            Object value = ((Map<?, ?>) parsed).get(key);
            return value instanceof String ? (String) value : null;
        } catch (JsonLite.ParseException e) {
            return null;
        }
    }

    // ------------------------------------------------------------------------------------------------------------- java.io

    private static byte[] readLimited(InputStream in, long max) throws IOException {
        java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
        byte[] buffer = new byte[8192];
        long total = 0;
        for (int n; (n = in.read(buffer)) > 0; ) {
            total += n;
            if (total > max) return null;
            out.write(buffer, 0, n);
        }
        return out.toByteArray();
    }

    private static boolean copyLimited(InputStream in, File target, long max) throws IOException {
        byte[] buffer = new byte[1 << 16];
        long total = 0;
        try (OutputStream out = new FileOutputStream(target)) {
            for (int n; (n = in.read(buffer)) > 0; ) {
                total += n;
                if (total > max) return false;
                out.write(buffer, 0, n);
            }
        }
        return true;
    }

    private static byte[] read(File f, long max) {
        return read(f, max, false);
    }

    /** At most max bytes of the file (prefix: the first max bytes of a longer one; else null for a longer one). */
    private static byte[] read(File f, long max, boolean prefix) {
        if (f == null || !f.isFile() || (!prefix && f.length() > max)) return null;
        try (InputStream in = new FileInputStream(f)) {
            byte[] b = new byte[(int) Math.min(max, f.length())];
            int at = 0;
            for (int n; at < b.length && (n = in.read(b, at, b.length - at)) > 0; ) at += n;
            return at == b.length ? b : java.util.Arrays.copyOf(b, at);
        } catch (IOException e) {
            return null;
        }
    }

    static void deleteTree(File f) {
        if (f == null || !f.exists()) return;
        File[] children = f.isDirectory() ? f.listFiles() : null;
        if (children != null) for (File c : children) deleteTree(c);
        //noinspection ResultOfMethodCallIgnored
        f.delete();
    }
}
