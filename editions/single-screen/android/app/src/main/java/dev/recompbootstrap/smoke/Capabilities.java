package dev.recompbootstrap.smoke;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Set;
import java.util.TreeSet;

/**
 * Which setting values the installed game build can honour (design section 3.3). Pure Java, immutable.
 *
 * The knowledge comes from the names of the input files the game library contains (CapabilityScanner finds them).
 * A default value is always supported. With no game library nothing but the defaults is supported.
 */
final class Capabilities {
    /**
     * Marker strings. A marker is not a file: it is a text a game build carries (zero-terminated, like a file name)
     * to announce a feature that a file name alone cannot prove.
     * GSR1_MARKER: the build contains the Snapdragon GSR 1 pass AND takes the word gsr1 from settings/scaler.txt
     * (in the library from v462: direct_present.h, the RENDER_DIRECT_GSR log format ends with it).
     * WORLD_LOD_MARKER: the build honours draw_distance in world-load.txt without a developer file (proposed by lane
     * world-load, SETTINGS-SCREEN.md section 6; in no build yet).
     * FRAME_GENERATION_MARKER: the build contains the picture generator of frame-generation stage 1b and is meant to be
     * switched by this screen (local-analysis/agents/frame-gen/DESIGN-stage1.md sections 1, 6 and 7): it makes a second
     * picture per drawn frame while files/private-trace/diag-fg-between or diag-fg-ahead exists (both: between) and
     * the pacer's fixed 30 fps cap (diag-pace-30) paces the game; with neither file every decision is as without the
     * generator. No build carries it yet (v464 holds only the timing dry run, diag-fg-pair-ahead / diag-fg-pair-between,
     * which makes no picture and is deliberately not looked at). The marker alone enables nothing: a value is offered
     * only when the build also contains its switch file's name and the name of the 30 fps cap file.
     * FRAME_GENERATION_AUTO_MARKER: the build makes the generator's in-between picture also while the automatic cap
     * (diag-pace-auto) paces the game, that cap's lower range of 20 and 15 fps included, when diag-fg-between and
     * diag-pace-auto-low exist beside the cap's file (written for game build v524: fg_gen.h
     * RECOMP_FGG_AUTO_CAPABILITY). Builds before it (v522 and v523 among them) read diag-pace-auto-low as a developer's
     * switch and do not carry the marker: for them nothing changes. This marker alone enables nothing either: the build
     * must also contain the name of diag-pace-auto-low (generationUnderAutomatic), and the in-between order must be a
     * value it has.
     * RENDER_STAGE_B_MARKER: the build shows a render size as it is drawn (render-resolution stage B, in the library
     * from v464: the end of a RENDER_DIRECT_SOURCE log format). With FSR 1 or GSR 1 the scaler works from the render
     * size, and exactly 1920x1080 on a 1920x1080 screen is shown 1:1 with no scaler and no sharpening. A build
     * without it (v463) brings every render size to 1280x720 first.
     */
    static final String GSR1_MARKER = "recomp-cap:gsr1";
    static final String WORLD_LOD_MARKER = "recomp-cap:wl-lod";
    static final String FRAME_GENERATION_MARKER = "recomp-cap:framegen1";
    static final String FRAME_GENERATION_AUTO_MARKER = "recomp-cap:framegen-auto1";
    static final String RENDER_STAGE_B_MARKER = "recomp-cap:render-stage-b";
    /**
     * Update 1 haptics: the export the app's haptics thread waits in (rumble.h; a library exports it together with
     * recomp_rumble_bind_v1, rumble_port.h needs both). An exported name is a zero-terminated string of the library's .dynstr, so the
     * scan finds it like a file name. Without it the Vibration row still works for the buttons' tick, and says the build has
     * no rumble (SettingsSchema.hint(key, value, capabilities)).
     */
    static final String RUMBLE_EXPORT = "recomp_rumble_wait_v1";
    /** Update 1 (the in-game creator, trainer 17 4): one of its refusal words, a literal of its own in creator_menu.h, so in every
     *  library that has the menu and in none before it (checked v963..v972). */
    static final String CREATOR_MENU_MARKER = "menu-already-open";
    /** Update 1 (ALLOCATION: Quick Menu Style): the game library's Interaction Menu export, int recomp_imenu_v1(int op); the side
     *  menu's Quick Menu Style row exists only with it (SideMenuRows). */
    static final String INTERACTION_MENU_EXPORT = "recomp_imenu_v1";
    /** Update 1 touch (TOUCH-DESIGN.md item 3): the game's own targeting modes, int recomp_aim_assist_v1(int mode); the Aim Assist row
     *  exists only with it. */
    static final String AIM_ASSIST_EXPORT = "recomp_aim_assist_v1";
    /** Update 1 touch (TOUCH-DESIGN.md item 4): void recomp_camera_turn_v1(float dYawDeg, float dPitchDeg), the gameplay camera turned
     *  directly; the camera rows exist only with it (without it the right side stays the right-stick swipe). */
    static final String CAMERA_TURN_EXPORT = "recomp_camera_turn_v1";
    /** Update 1 P6: a game library with My Music exports recomp_my_music_v1 (its name stands in the library's symbol table). */
    static final String MY_MUSIC_MARKER = "recomp_my_music_v1";
    /** qol-fill: the build shrinks the HUD into the visible part when the app fills the screen (single-screen edition v712, qol_hud_fit.h). */
    static final String SCREEN_FILL_MARKER = "recomp-cap:qol-fill1";
    /** Next update (DLC): the library takes --stfs-content-directory (v1357+, v1922 has it); an older one would get an argument it does not know. */
    static final String STFS_MARKER = "--stfs-content-directory";

    static final String REASON_NO_LIBRARY = "Game code is not installed";
    static final String REASON_NOT_IN_BUILD = "Not in the installed game build";
    static final String REASON_NO_UNCAPPED = "No game build can run without a frame cap yet";
    static final String REASON_INPUT = "Needs Android 11 or newer and an app build that has this option";
    static final String REASON_NOT_A_VALUE = "Not a value of this setting";
    static final String REASON_NOT_BUILT = "Not in this version";
    static final String REASON_NEEDS_463 = REASON_NOT_IN_BUILD + " (needs game build v463 or newer)";
    static final String REASON_LOD_LOCKED = "Not in this version";

    private final TreeSet<String> names;
    private final boolean libraryPresent;
    private final boolean inputOptionInApp;

    private Capabilities(Set<String> names, boolean libraryPresent, boolean inputOptionInApp) {
        this.names = new TreeSet<String>(names);
        this.libraryPresent = libraryPresent;
        this.inputOptionInApp = inputOptionInApp;
    }

    /**
     * namesInLibrary: the probe names found in the game library (after the lead's override file was applied).
     * libraryPresent: false when there is no game library; the names are then ignored.
     * inputOptionInApp: the low-delay input option exists in this app build and the device runs Android 11 or newer.
     */
    static Capabilities of(Set<String> namesInLibrary, boolean libraryPresent, boolean inputOptionInApp) {
        return new Capabilities(libraryPresent ? namesInLibrary : Collections.<String>emptySet(), libraryPresent, inputOptionInApp);
    }

    /** True when the game library contains that name (a base name such as "diag-pace-40", or the GSR 1 marker). */
    boolean has(String name) {
        return names.contains(name);
    }

    /** has() for a path of RuntimeMapping, e.g. "private-trace/diag-pace-40". */
    boolean reads(String ownedPath) {
        return has(RuntimeMapping.name(ownedPath));
    }

    /** IllegalArgumentException for an unknown key. A value the setting cannot hold is not supported. */
    boolean valueSupported(String key, int value) {
        return reason(key, value) == null;
    }

    /** null when the value is supported; otherwise the one-line reason shown under the row. */
    String reason(String key, int value) {
        SettingSpec spec = SettingsSchema.spec(key);
        if (!spec.valid(value)) return REASON_NOT_A_VALUE;
        if (value == spec.defaultValue) return null;
        if (key.equals(SettingsSchema.APP_ICON)) return null;   // 2026-11-22: the app's own row (the launcher icon), with or without game code
        if (!libraryPresent) return REASON_NO_LIBRARY;
        if (key.equals(SettingsSchema.PERFORMANCE_PRESET)) return PerformancePresets.reason(this, value);
        if (key.equals(SettingsSchema.MY_MUSIC) || key.equals(SettingsSchema.MY_MUSIC_VOLUME) || key.equals(SettingsSchema.MY_MUSIC_ORDER)) {
            return has(MY_MUSIC_MARKER) ? null : REASON_NOT_IN_BUILD; // (Update 1 P6: read by this app; needs the library's My Music)
        }
        if (key.equals(SettingsSchema.FRAME_CAP)) {
            if (value == SettingsSchema.CAP_OFF) return REASON_NO_UNCAPPED;
            if (value == SettingsSchema.CAP_30) {
                return reads(RuntimeMapping.PACE_30) || reads(RuntimeMapping.LIMIT30) ? null : needs(460);
            }
            String file = value == SettingsSchema.CAP_40 ? RuntimeMapping.PACE_40
                    : value == SettingsSchema.CAP_24 ? RuntimeMapping.PACE_24 : RuntimeMapping.PACE_AUTO;
            return reads(file) ? null : needs(460);
        }
        if (key.equals(SettingsSchema.SCALER)) {
            // Nearest is "no scaler input says otherwise": a build that reads no scaler input at all cannot be told.
            if (value == SettingsSchema.SCALER_NEAREST) return scalerInputs() ? null : REASON_NOT_IN_BUILD;
            if (value == SettingsSchema.SCALER_BICUBIC) {
                return reads(RuntimeMapping.SCALER_TXT) || reads(RuntimeMapping.SCALE_CUBIC) ? null : REASON_NOT_IN_BUILD;
            }
            return reads(RuntimeMapping.SCALER_TXT) && has(GSR1_MARKER) ? null : needs(462);
        }
        if (key.equals(SettingsSchema.FSR_SHARPNESS)) {
            return reads(RuntimeMapping.SHARPNESS_TXT) || reads(RuntimeMapping.FSR1_STOPS) ? null : REASON_NOT_IN_BUILD;
        }
        if (key.equals(SettingsSchema.RENDER_SCALE)) {
            return reads(RuntimeMapping.RENDER_SCALE_TXT) ? null : REASON_NEEDS_463;
        }
        if (key.equals(SettingsSchema.FRAME_GENERATION)) {
            // Live only in a build that announces its generator; the dry-run names prove nothing (see the marker's text).
            if (!has(FRAME_GENERATION_MARKER)) return REASON_NOT_BUILT;
            String file = value == SettingsSchema.FG_BETWEEN ? RuntimeMapping.FG_BETWEEN : RuntimeMapping.FG_AHEAD;
            // The generator makes its pictures only under the pacer's 30 fps cap, so that file must be in the build too.
            return reads(file) && reads(RuntimeMapping.PACE_30) ? null : REASON_NOT_IN_BUILD;
        }
        if (key.equals(SettingsSchema.FPS_OVERLAY)) {
            return reads(RuntimeMapping.FPS_OVERLAY) ? null : REASON_NOT_IN_BUILD;
        }
        if (key.equals(SettingsSchema.TOUCH_CONTROLS) || key.equals(SettingsSchema.TOUCH_KEEP) || key.equals(SettingsSchema.TOUCH_SIZE)
                || key.equals(SettingsSchema.TOUCH_OPACITY) || key.equals(SettingsSchema.TOUCH_LAYOUT)) {
            return null; // (touch-controls: the app's own; any game build)
        }
        if (key.equals(SettingsSchema.HAPTICS)) {
            // Update 1 haptics: the app's own row, live in any build for the buttons' tick; the game's rumble only with a library that
            // exports RUMBLE_EXPORT (rumble()), and the row's text says which (SettingsSchema.hint(key, value, capabilities))
            return null;
        }
        if (key.equals(SettingsSchema.GPU_DRIVER) || key.equals(SettingsSchema.TURNIP_RENDER)
                || key.equals(SettingsSchema.TURNIP_LRZ) || key.equals(SettingsSchema.TURNIP_TILES)
                || key.equals(SettingsSchema.TURNIP_TEXFAST) || key.equals(SettingsSchema.EARLY_SUBMIT)) {
            return null; // (fork: the app's own loader reads settings/gpu-driver.txt; any game build)
        }
        if (key.equals(SettingsSchema.MENU_MUSIC)) {
            return null; // (next update: the app's own launcher music; any game build)
        }
        if (key.equals(SettingsSchema.SCREEN_FILL)) {
            return has(SCREEN_FILL_MARKER) ? null : REASON_NOT_IN_BUILD; // (Fill without the HUD shrink would cut the HUD off)
        }
        if (key.equals(SettingsSchema.SCRIPT_MODS)) {
            return reads(RuntimeMapping.MODS_TXT) ? null : REASON_NOT_IN_BUILD; // (script-mods: the library reads settings/mods.txt)
        }
        if (key.equals(SettingsSchema.LANGUAGE)) {
            return reads(RuntimeMapping.LANGUAGE_TXT) ? null : REASON_NOT_IN_BUILD; // (2026-11-22: the library reads settings/language.txt, v1511+)
        }
        if (key.equals(SettingsSchema.DLC_PACKS)) {
            return has(STFS_MARKER) ? null : REASON_NOT_IN_BUILD; // (the app writes the switch; only a library with the STFS content device)
        }
        if (key.equals(SettingsSchema.INPUT_UNBUFFERED)) {
            return inputOptionInApp ? null : REASON_INPUT;
        }
        // the world sliders share one input file; draw distance is also locked inside the runtime
        if (!reads(RuntimeMapping.WORLD_LOAD_TXT)) return needs(461);
        if (key.equals(SettingsSchema.WORLD_DRAW_DISTANCE)) return has(WORLD_LOD_MARKER) ? null : REASON_LOD_LOCKED;
        return null;
    }

    /** True when the build reads any input that chooses the scaler (the word file or one of the two switch files). */
    boolean scalerInputs() {
        return reads(RuntimeMapping.SCALER_TXT) || reads(RuntimeMapping.SCALE_FSR1) || reads(RuntimeMapping.SCALE_CUBIC);
    }

    private static String needs(int build) {
        return REASON_NOT_IN_BUILD + " (needs game build v" + build + " or newer)";
    }

    /** True when the build reads render-scale.txt and shows the render size as it is drawn (RENDER_STAGE_B_MARKER). */
    boolean renderStageB() {
        return has(RENDER_STAGE_B_MARKER) && reads(RuntimeMapping.RENDER_SCALE_TXT);
    }

    /**
     * True when the build makes frame generation's in-between picture under the automatic cap too: it announces that
     * (FRAME_GENERATION_AUTO_MARKER) and reads the switch file of that cap's lower range, which RuntimeMapping then
     * writes and removes together with the generation switch.
     */
    boolean generationUnderAutomatic() {
        return has(FRAME_GENERATION_AUTO_MARKER) && reads(RuntimeMapping.PACE_AUTO_LOW);
    }

    /**
     * True when frame generation makes its second picture under this frame cap with this order chosen: either order
     * under the fixed 30 fps cap (SettingsSchema.generationPaced), and the in-between order under the automatic cap in
     * a build of generationUnderAutomatic(). The predicted order under the automatic cap is as in every build before:
     * no picture. cap and generation are values of the Frame Rate Cap and Frame Generation settings.
     */
    boolean generationPaced(int cap, int generation) {
        if (SettingsSchema.generationPaced(cap)) return true;
        return cap == SettingsSchema.CAP_AUTO && generation == SettingsSchema.FG_BETWEEN && generationUnderAutomatic();
    }

    /**
     * True when the row offers the value as a step. Every supported value is offered, with one exception: in a
     * stage B build the Render Resolution row has five named modes, and 50 % and 125 % are not among them. Those two
     * stay supported - the build honours them, so a saved one is shown and written as it is - but the row does not
     * step onto them.
     */
    boolean offered(String key, int value) {
        if (!valueSupported(key, value)) return false;
        // (Custom is what the rows hold: shown, never a step of the preset row - the rows themselves change it)
        if (key.equals(SettingsSchema.PERFORMANCE_PRESET) && value == PerformancePresets.CUSTOM) return false;
        return !(key.equals(SettingsSchema.RENDER_SCALE) && renderStageB() && !SettingsSchema.renderMode(value));
    }

    /** The value itself when it is supported, otherwise the setting's default. */
    int effective(String key, int value) {
        return valueSupported(key, value) ? value : SettingsSchema.spec(key).defaultValue;
    }

    /** True when at least one non-default value is supported (false: the row is disabled). */
    boolean anyChoice(String key) {
        SettingSpec spec = SettingsSchema.spec(key);
        for (int value = spec.min; value <= spec.max; value += spec.step) {
            if (value != spec.defaultValue && valueSupported(key, value)) return true;
        }
        return false;
    }

    /** Update 1 haptics: the game library exports the rumble wait (RUMBLE_EXPORT): the game's rumble reaches the device's motor. */
    boolean rumble() {
        return has(RUMBLE_EXPORT);
    }

    /** Update 1: the game library has the in-game creator (trainer 17 4, state bit 22): the Online page offers Open Creator. */
    boolean creatorMenu() {
        return has(CREATOR_MENU_MARKER);
    }

    /** Update 1: the game library has the Interaction Menu (INTERACTION_MENU_EXPORT). */
    /** The swipe camera is offered only once a library's camera turn has passed its device check (main 2026-11-07: v988's pitch had no
     *  effect, a combined turn was refused). Released 2026-11-08 (lead) after Fold touch check 3 on v1090: the swipe's turns accepted
     *  (ret 0, the swipe's sign) and the view turning both ways. Still gated on the library's export, so an older library hides the rows. */
    static boolean cameraTurnReleased = true;

    boolean cameraTurn() {
        return cameraTurnReleased && has(CAMERA_TURN_EXPORT);
    }

    boolean aimAssist() {
        return has(AIM_ASSIST_EXPORT);
    }

    boolean interactionMenu() {
        return has(INTERACTION_MENU_EXPORT);
    }

    /** The names found in the game library, sorted (for the About screen). Unmodifiable. */
    List<String> names() {
        return Collections.unmodifiableList(new ArrayList<String>(names));
    }
}
