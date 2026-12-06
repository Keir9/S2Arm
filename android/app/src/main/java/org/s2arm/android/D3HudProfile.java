package org.s2arm.android;

import java.nio.ByteBuffer;

/**
 * Diablo III: Eternal Collection (Switch TitleID 01001B300B9BE000) HUD capture profile
 * and battle-HUD presence detector.
 *
 * Calibrated from Y700 2560x1600 (16:9 centered viewport x=0, y=80, w=2560, h=1440):
 *   - Switch console HUD has NO circular PC orbs: bottom-left consists of circular portrait,
 *     horizontal crimson health bar, horizontal class resource bar, and a single row of
 *     [Potion R | A | ZR | X | Y | B | ZL] spaced 90px apart (du = 90/2560 = 0.03516).
 *   - 6 Active Skills : A (Lv1), ZR (Lv2), X (Lv4), Y (Lv9), B (Lv14), ZL (Lv19)
 *   - Health Potion   : R
 *   - Target Lock     : L
 *   - Character Menu  : PLUS (+)
 *   - Pause Menu      : MINUS (-)
 *   - D-Pad           : Right=Town Portal, Down=Map, Up=Quick Equip, Left=Season Journey
 *   - Right Stick     : Evade / Roll
 *
 * ROI & Native Capture Layout Contract (matches backend_vulkan_hud_capture.inc):
 *   - uvRects4: normalized [u0, v0, u1, v1] inside the 16:9 game frame (u left->right,
 *     v top->bottom, excluding top/bottom 80px letterbox bars).
 *   - pollHudIcons output: horizontal strip atlas, width = count * tilePx, height = tilePx,
 *     RGBA_8888 (alpha forced 255, Y-upright, visually sRGB-accurate).
 *     Slot i resides at pixel rect [i * tilePx, 0, (i + 1) * tilePx, tilePx].
 *
 * Slot order (9 slots total, <= native max 10):
 *   0 : Skill A  (BIT_A,  HUD bar slot 1)
 *   1 : Skill B  (BIT_B,  HUD bar slot 5)
 *   2 : Skill X  (BIT_X,  HUD bar slot 3)
 *   3 : Skill Y  (BIT_Y,  HUD bar slot 4)
 *   4 : Skill ZL (BIT_ZL, HUD bar slot 6)
 *   5 : Skill ZR (BIT_ZR, HUD bar slot 2)
 *   6 : Potion R (BIT_R,  HUD bar slot 0)
 *   7 : Crimson Health Bar left segment anchor (u=0.11719..0.16500, v=0.85486..0.86597)
 *   8 : Class Resource Bar anchor              (u=0.13086..0.25781, v=0.87569..0.88264)
 */
public final class D3HudProfile {
    public static final String TITLE_ID = "01001B300B9BE000";

    public static final int SLOT_SKILL_A = 0;
    public static final int SLOT_SKILL_B = 1;
    public static final int SLOT_SKILL_X = 2;
    public static final int SLOT_SKILL_Y = 3;
    public static final int SLOT_SKILL_ZL = 4;
    public static final int SLOT_SKILL_ZR = 5;
    public static final int SLOT_POTION_R = 6;
    public static final int SLOT_ANCHOR_LIFE = 7;
    public static final int SLOT_ANCHOR_RESOURCE = 8;
    public static final int SLOT_BOTTOM_ANCHOR = 9;

    public static final int ICON_SLOT_COUNT = 7;   // 6 skills + 1 potion drawn on buttons
    public static final int TOTAL_ROI_COUNT = 10;  // 7 icons + 3 HUD/menu presence anchors (max 10)
    public static final int TILE_PX = 64;          // 64x64 RGBA8 per ROI
    public static final int STRIDE_FRAMES = 4;     // R2-4: 15 Hz steady capture on 60 FPS game (60 Hz during 600ms touch burst)

    // Calibrated 16:9 normalized UV rects [u0, v0, u1, v1] measured on Y700 (#16/#17).
    // Skill icons use tight 56x56 crop (y=1387..1443) and Potion uses 52x52 crop (y=1388..1440)
    // to minimize the original white Switch button badge along y=1431..1459.
    private static final float[] CALIBRATED_ROIS_16_9 = {
        // 0: Skill A  (HUD slot 1, center 226,1416 -> 198..254, 1387..1443)
        0.07734f, 0.90764f, 0.09922f, 0.94653f,
        // 1: Skill B  (HUD slot 5, center 586,1416 -> 558..614, 1387..1443)
        0.21797f, 0.90764f, 0.23984f, 0.94653f,
        // 2: Skill X  (HUD slot 3, center 406,1416 -> 378..434, 1387..1443)
        0.14766f, 0.90764f, 0.16953f, 0.94653f,
        // 3: Skill Y  (HUD slot 4, center 496,1416 -> 468..524, 1387..1443)
        0.18281f, 0.90764f, 0.20469f, 0.94653f,
        // 4: Skill ZL (HUD slot 6, center 676,1416 -> 648..704, 1387..1443)
        0.25313f, 0.90764f, 0.27500f, 0.94653f,
        // 5: Skill ZR (HUD slot 2, center 316,1416 -> 288..344, 1387..1443)
        0.11250f, 0.90764f, 0.13438f, 0.94653f,
        // 6: Potion R (HUD slot 0, center 136,1416 -> 110..162, 1388..1440)
        0.04297f, 0.90833f, 0.06328f, 0.94444f,
        // 7: Crimson Health Bar left-segment anchor (avoids low-HP right shrink; avg RGB ~164,11,10)
        0.11719f, 0.85486f, 0.16500f, 0.86597f,
        // 8: Class Resource Bar anchor (335..660, 1341..1351)
        0.13086f, 0.87569f, 0.25781f, 0.88264f,
        // 9: Bottom center deep-scrim anchor (bottom 4% inside active frame; catches menus & NPC dialogue scrim)
        0.33200f, 0.95000f, 0.66800f, 0.99000f
    };

    // Calibrated native 16:10 normalized UV rects [u0, v0, u1, v1] measured on Y700 2560x1600
    // (native 1600x1000 render -> full 2560x1600 display, zero black bars, 1:1 square 60x60 icons,
    //  100px slot pitch: Slot 0 Potion R center x=142, Slot 1..6 centers x=242 + (s-1)*100, y=1452..1512).
    private static final float[] CALIBRATED_ROIS_16_10 = {
        // 0: Skill A  (HUD slot 1, 212..272, 1452..1512, 60x60)
        0.08281f, 0.90750f, 0.10625f, 0.94500f,
        // 1: Skill B  (HUD slot 5, 612..672, 1452..1512, 60x60)
        0.23906f, 0.90750f, 0.26250f, 0.94500f,
        // 2: Skill X  (HUD slot 3, 412..472, 1452..1512, 60x60)
        0.16094f, 0.90750f, 0.18438f, 0.94500f,
        // 3: Skill Y  (HUD slot 4, 512..572, 1452..1512, 60x60)
        0.20000f, 0.90750f, 0.22344f, 0.94500f,
        // 4: Skill ZL (HUD slot 6, 712..772, 1452..1512, 60x60)
        0.27813f, 0.90750f, 0.30156f, 0.94500f,
        // 5: Skill ZR (HUD slot 2, 312..372, 1452..1512, 60x60)
        0.12188f, 0.90750f, 0.14531f, 0.94500f,
        // 6: Potion R (HUD slot 0, 114..170, 1453..1509, 56x56)
        0.04453f, 0.90813f, 0.06641f, 0.94313f,
        // 7: Crimson Health Bar left-segment anchor (345..475, 1368..1386)
        0.13477f, 0.85500f, 0.18555f, 0.86625f,
        // 8: Class Resource Bar anchor (345..740, 1403..1413)
        0.13477f, 0.87688f, 0.28906f, 0.88313f,
        // 9: Bottom center deep-scrim anchor (x=850..1710, y=1520..1584 on 2560x1600; below bright floor gradient)
        0.33200f, 0.95000f, 0.66800f, 0.99000f
    };

    private float[] rois;
    private int roiCount;
    private boolean roisCalibrated;
    private boolean customOverride;
    private boolean using16By10;
    private boolean nativeAspect1610 = true;
    private float lastDisplayAspect;

    public D3HudProfile() {
        this.rois = CALIBRATED_ROIS_16_9.clone();
        this.roiCount = TOTAL_ROI_COUNT;
        this.roisCalibrated = true;
    }

    /**
     * Selects the aspect-matched calibrated HUD ROI profile for the active display.
     * Native 16:10 (e.g. Y700 2560x1600, aspect ~1.60) renders 1600x1000 full-screen so
     * Blizzard HUD elements scale uniformly by 10/9 horizontally and vertically.
     * Returns true if the active ROI array changed and native capture should be reconfigured.
     */
    public boolean selectDisplayAspect(float aspect) {
        if (!Float.isFinite(aspect) || aspect <= 0f) return false;
        lastDisplayAspect = aspect;
        if (customOverride) return false;
        boolean want16By10 = nativeAspect1610 && aspect < 1.70f;
        if (want16By10 == using16By10) return false;
        using16By10 = want16By10;
        this.rois = (want16By10 ? CALIBRATED_ROIS_16_10 : CALIBRATED_ROIS_16_9).clone();
        this.roiCount = TOTAL_ROI_COUNT;
        this.roisCalibrated = true;
        return true;
    }

    public boolean setNativeAspect1610(boolean enabled) {
        if (this.nativeAspect1610 == enabled) return false;
        this.nativeAspect1610 = enabled;
        if (customOverride || lastDisplayAspect <= 0f) return false;
        boolean want16By10 = enabled && lastDisplayAspect < 1.70f;
        if (want16By10 == using16By10) return false;
        using16By10 = want16By10;
        this.rois = (want16By10 ? CALIBRATED_ROIS_16_10 : CALIBRATED_ROIS_16_9).clone();
        this.roiCount = TOTAL_ROI_COUNT;
        this.roisCalibrated = true;
        return true;
    }

    /** Applies custom ROI override from d3_tuning.json, or clears override when null/empty. Returns true if ROIs changed. */
    public boolean applyRoisOverride(float[] uvRects4, int count) {
        if (uvRects4 == null || count <= 0) {
            if (!customOverride) return false;
            customOverride = false;
            boolean want16By10 = nativeAspect1610 && lastDisplayAspect > 0f && lastDisplayAspect < 1.70f;
            using16By10 = want16By10;
            this.rois = (want16By10 ? CALIBRATED_ROIS_16_10 : CALIBRATED_ROIS_16_9).clone();
            this.roiCount = TOTAL_ROI_COUNT;
            this.roisCalibrated = true;
            return true;
        }
        if (count > 10 || uvRects4.length < count * 4) return false;
        float[] copy = new float[count * 4];
        for (int i = 0; i < count * 4; i++) {
            float v = uvRects4[i];
            copy[i] = Float.isFinite(v) ? Math.max(0f, Math.min(1f, v)) : 0f;
        }
        boolean same = customOverride && this.roiCount == count && java.util.Arrays.equals(this.rois, copy);
        this.rois = copy;
        this.roiCount = count;
        this.roisCalibrated = true;
        this.customOverride = true;
        return !same;
    }

    public int roiCount() {
        return roiCount;
    }

    public boolean isCalibrated() {
        return roisCalibrated;
    }

    /** Returns a defensive copy of the [u0, v0, u1, v1] * roiCount array for NativeBridge. */
    public float[] copyRoiRects() {
        return rois.clone();
    }

    /** Updates ROI rectangles at runtime (e.g. from device calibration override). */
    public void updateRois(float[] uvRects4, int count, boolean calibrated) {
        if (uvRects4 == null || count <= 0 || count > 10 || uvRects4.length < count * 4) return;
        float[] copy = new float[count * 4];
        for (int i = 0; i < count * 4; i++) {
            float v = uvRects4[i];
            copy[i] = Float.isFinite(v) ? Math.max(0f, Math.min(1f, v)) : 0f;
        }
        this.rois = copy;
        this.roiCount = count;
        this.roisCalibrated = calibrated;
        this.customOverride = true;
    }

    /**
     * Zero-allocation battle-HUD presence & per-slot icon validity analyzer.
     *
     * Reads directly from the horizontal RGBA_8888 strip atlas returned by pollHudIcons()
     * (width = count * tilePx, height = tilePx, rowStride = count * tilePx * 4 bytes).
     * Uses asymmetric hysteresis:
     *   - Strict entry rules (always require skill/potion/resource corroboration and reject
     *     fullscreen red cutscenes/death flashes);
     *   - Resilient combat retention so <10% HP + potion cooldown + empty resource never
     *     prematurely tears down combat controls into menu mode.
     */
    public static final class HudPresenceDetector {
        private static final int DEFAULT_ENTER_COMBAT_FRAMES = 2;  // ~33-50ms
        private static final int DEFAULT_LEAVE_COMBAT_FRAMES = 2;  // ~33-50ms
        private static final float BOT_SCRIM_ENTER_MEAN = 8.5f;
        private static final int BOT_SCRIM_ENTER_P95 = 16;
        private static final float BOT_SCRIM_EXIT_MEAN = 10.5f;
        private static final int BOT_SCRIM_EXIT_P95 = 18;
        private static final float BOT_PROMPT_HI_RATIO = 0.002f;

        private int enterCombatFrames = DEFAULT_ENTER_COMBAT_FRAMES;
        private int leaveCombatFrames = DEFAULT_LEAVE_COMBAT_FRAMES;

        public void setHysteresisFrames(int enterFrames, int leaveFrames) {
            this.enterCombatFrames = Math.max(1, Math.min(30, enterFrames));
            this.leaveCombatFrames = Math.max(1, Math.min(60, leaveFrames));
        }

        public int enterCombatFrames() { return enterCombatFrames; }
        public int leaveCombatFrames() { return leaveCombatFrames; }

        private static final int SLOT_FP_LEN = 25; // 5x5 interior luminance fingerprint (zero-alloc)
        private static final int SLOT_ENTER_STABLE_FRAMES = 3;
        private static final int SLOT_LEAVE_MISS_FRAMES = 4;
        private final boolean[] slotHasIcon = new boolean[ICON_SLOT_COUNT];
        private final byte[][] slotPrevFp = new byte[ICON_SLOT_COUNT][SLOT_FP_LEN];
        private final boolean[] slotHasPrevFp = new boolean[ICON_SLOT_COUNT];
        private final int[] slotEnterStreak = new int[ICON_SLOT_COUNT];
        private final int[] slotLeaveStreak = new int[ICON_SLOT_COUNT];
        private final int[] botLumHist = new int[256];
        private boolean combatHudActive;
        private boolean hasEverDetectedHud;
        private boolean bottomScrimActive;
        private int positiveStreak;
        private int negativeStreak;
        private float lastLifeRedRatio;
        private int lastPopulatedSkills;
        private float lastBotMean;
        private int lastBotP95;
        private float lastBotHiRatio;

        public void reset() {
            combatHudActive = false;
            bottomScrimActive = false;
            positiveStreak = 0;
            negativeStreak = 0;
            lastLifeRedRatio = 0f;
            lastPopulatedSkills = 0;
            lastBotMean = 0f;
            lastBotP95 = 0;
            lastBotHiRatio = 0f;
            for (int i = 0; i < ICON_SLOT_COUNT; i++) {
                slotHasIcon[i] = false;
                slotHasPrevFp[i] = false;
                slotEnterStreak[i] = 0;
                slotLeaveStreak[i] = 0;
            }
        }

        public boolean isCombatHudActive() {
            return combatHudActive;
        }

        public boolean hasEverDetectedHud() {
            return hasEverDetectedHud;
        }

        public boolean slotHasIcon(int slot) {
            return slot >= 0 && slot < ICON_SLOT_COUNT && slotHasIcon[slot];
        }

        public float lastLifeRedRatio() {
            return lastLifeRedRatio;
        }

        public int lastPopulatedSkills() {
            return lastPopulatedSkills;
        }

        public float lastBotMean() {
            return lastBotMean;
        }

        public int lastBotP95() {
            return lastBotP95;
        }

        public float lastBotHiRatio() {
            return lastBotHiRatio;
        }

        public boolean isBottomScrimActive() {
            return bottomScrimActive;
        }

        /**
         * Inspects the horizontal RGBA8 strip atlas (width = count * tilePx, height = tilePx).
         * Returns true if {@link #isCombatHudActive()} changed state on this sample.
         */
        public boolean analyzeStrip(ByteBuffer rgba, int count, int tilePx) {
            return analyzeStrip(rgba, count, tilePx, false, false);
        }

        /**
         * Inspects the horizontal RGBA8 strip atlas with optional one-shot predictive acceleration
         * after mode-switching button releases (requires pixel confirmation before switching).
         */
        public boolean analyzeStrip(ByteBuffer rgba, int count, int tilePx,
                                    boolean fastLeave, boolean fastEnter) {
            if (rgba == null || count <= 0 || tilePx <= 0) return false;
            int stripWidthPx = count * tilePx;
            int rowStride = stripWidthPx * 4;
            if (rgba.capacity() < rowStride * tilePx) return false;

            int step = Math.max(1, tilePx / 16);
            int margin = Math.max(2, tilePx / 8);

            // 1. Evaluate each icon slot (0..6: 6 skills + Potion R) inside the horizontal strip.
            //    Empty/locked D3 Switch skill slots expose bare 3D game world (ground/NPCs/torches).
            //    Require sharp 2D illustrated edge density + dark circular medallion corners + 3-frame
            //    temporal stability before displaying a slot icon, while keeping rawStrictCount instant
            //    for 19ms Menu -> Combat HUD transition.
            int populatedSkills = 0;
            int strictSkillsNow = 0;
            boolean strictPotionNow = false;
            int iconSlots = Math.min(ICON_SLOT_COUNT, count);
            for (int s = 0; s < iconSlots; s++) {
                int xBase = s * tilePx;
                boolean strictIcon = hasStrictIconSignature(rgba, xBase, rowStride, tilePx, margin, step);
                boolean looseIcon = strictIcon || hasLooseIconTexture(rgba, xBase, rowStride, tilePx, margin, step);
                float fpDiff = updateAndDiffSlotFingerprint(s, rgba, xBase, rowStride, tilePx);
                boolean stable = slotHasPrevFp[s] && fpDiff <= 11.0f;

                if (strictIcon) {
                    if (s < 6) strictSkillsNow++;
                    else if (s == SLOT_POTION_R) strictPotionNow = true;
                }

                if (!slotHasIcon[s]) {
                    slotLeaveStreak[s] = 0;
                    if (strictIcon && stable) {
                        if (++slotEnterStreak[s] >= SLOT_ENTER_STABLE_FRAMES) {
                            slotHasIcon[s] = true;
                            slotEnterStreak[s] = 0;
                        }
                    } else if (strictIcon && !slotHasPrevFp[s]) {
                        slotEnterStreak[s] = 1;
                    } else {
                        slotEnterStreak[s] = 0;
                    }
                } else {
                    slotEnterStreak[s] = 0;
                    if (looseIcon && (strictIcon || fpDiff <= 18.0f)) {
                        slotLeaveStreak[s] = 0;
                    } else if (++slotLeaveStreak[s] >= SLOT_LEAVE_MISS_FRAMES) {
                        slotHasIcon[s] = false;
                        slotLeaveStreak[s] = 0;
                    }
                }
                slotHasPrevFp[s] = true;
                if (s < 6 && slotHasIcon[s]) populatedSkills++;
            }
            for (int s = iconSlots; s < ICON_SLOT_COUNT; s++) {
                slotHasIcon[s] = false;
                slotHasPrevFp[s] = false;
                slotEnterStreak[s] = 0;
                slotLeaveStreak[s] = 0;
            }
            int effectiveSkills = Math.max(populatedSkills, strictSkillsNow);
            boolean potionPopulated = slotHasIcon[SLOT_POTION_R] || strictPotionNow;
            float potionRedRatio = count > SLOT_POTION_R
                    ? measureCrimsonRatio(rgba, SLOT_POTION_R * tilePx, rowStride, tilePx, margin, step)
                    : 0f;
            lastPopulatedSkills = effectiveSkills;

            // 2. Evaluate Crimson Health Bar left-segment anchor (slot 7: R>110, R-G>70, R-B>70).
            float lifeRedRatio = 0f;
            boolean lifeAnchorChecked = count > SLOT_ANCHOR_LIFE;
            if (lifeAnchorChecked) {
                lifeRedRatio = measureCrimsonRatio(rgba, SLOT_ANCHOR_LIFE * tilePx, rowStride, tilePx, margin, step);
            }
            lastLifeRedRatio = lifeRedRatio;

            // 3. Evaluate Class Resource Bar anchor (slot 8) + crimson wash check to reject fullscreen red flashes.
            boolean resourceAnchorChecked = count > SLOT_ANCHOR_RESOURCE;
            boolean resourceAlive = false;
            float resourceRedRatio = 0f;
            if (resourceAnchorChecked) {
                resourceAlive = measureChromaRatio(rgba, SLOT_ANCHOR_RESOURCE * tilePx, rowStride, tilePx, margin, step) >= 0.14f;
                resourceRedRatio = measureCrimsonRatio(rgba, SLOT_ANCHOR_RESOURCE * tilePx, rowStride, tilePx, margin, step);
            }

            // 4. Evaluate Bottom Center Anchor (slot 9: u=0.332..0.668, v=0.950..0.990)
            //    - Fullscreen menus/maps/stash/blacksmith darken the bottom edge (mean < 8.5, p95 < 16)
            //      and/or display high-contrast white prompt glyphs.
            //    - NPC dialogue popups (e.g. Nek the Brawler / Orek) keep the health bar visible while
            //      pulling a deep black bottom scrim (mean ~3.5-5.4, p95 ~7-12 vs gameplay mean >= 14.3, p95 >= 24).
            boolean bottomAnchorChecked = count > SLOT_BOTTOM_ANCHOR;
            if (bottomAnchorChecked) {
                measureBottomAnchor(rgba, SLOT_BOTTOM_ANCHOR * tilePx, rowStride, tilePx);
                if (!bottomScrimActive) {
                    if (lastBotMean < BOT_SCRIM_ENTER_MEAN && lastBotP95 < BOT_SCRIM_ENTER_P95) {
                        bottomScrimActive = true;
                    }
                } else {
                    if (lastBotMean >= BOT_SCRIM_EXIT_MEAN || lastBotP95 >= BOT_SCRIM_EXIT_P95) {
                        bottomScrimActive = false;
                    }
                }
            } else {
                bottomScrimActive = false;
                lastBotMean = 0f;
                lastBotP95 = 0;
                lastBotHiRatio = 0f;
            }

            // Fullscreen red fade / boss transition / death red flash saturates health, potion & resource
            // anchors simultaneously with uniform crimson -> never misclassify as live combat HUD.
            boolean fullscreenRedWash = lifeAnchorChecked
                    && lifeRedRatio >= 0.75f
                    && potionRedRatio >= 0.75f
                    && (resourceAnchorChecked ? resourceRedRatio >= 0.75f : effectiveSkills == 0);

            // Asymmetric battle HUD heuristic:
            //   - Live combat HUD is NEVER overridden by dark bottom floor/cliff/dungeon pixels while the
            //     bottom-left health/resource/skill bar is present (0% false menu switch in dark dungeons).
            //   - Fullscreen menu fast confirmation: missing health bar (<0.03) + Slot 9 dark bottom bar
            //     (bottomScrimActive) or high-contrast white prompt text immediately confirms Menu mode
            //     even when fullscreen map/UI artwork happens to trigger Slot 8 chroma.
            //   - Entering combat: requires corroboration between health/resource/potion and bottom icon bar
            //     (no standalone lifeRedRatio >= 0.60 bypass that red cutscenes could trigger).
            //   - Staying in combat: resilient down to <10% critical HP even when potion is on cooldown
            //     and class resource is temporarily empty.
            boolean hudLooksPresent;
            if (fullscreenRedWash) {
                hudLooksPresent = false;
            } else if (lifeAnchorChecked && lifeRedRatio < 0.03f && bottomAnchorChecked
                    && (bottomScrimActive || lastBotHiRatio >= BOT_PROMPT_HI_RATIO)) {
                hudLooksPresent = false;
            } else if (lifeAnchorChecked) {
                boolean hasAnyBarIcon = effectiveSkills >= 1 || potionPopulated;
                if (!combatHudActive) {
                    hudLooksPresent = (lifeRedRatio >= 0.22f && hasAnyBarIcon)
                            || (lifeRedRatio >= 0.08f && (potionRedRatio >= 0.06f || resourceAlive) && hasAnyBarIcon)
                            || (effectiveSkills >= 2 && (resourceAlive || potionRedRatio >= 0.06f));
                } else {
                    hudLooksPresent = (lifeRedRatio >= 0.03f && hasAnyBarIcon)
                            || (resourceAlive && hasAnyBarIcon)
                            || (potionRedRatio >= 0.05f && effectiveSkills >= 1)
                            || (effectiveSkills >= 2 && potionPopulated);
                }
            } else {
                hudLooksPresent = effectiveSkills >= 1 && potionPopulated;
            }

            int effEnter = fastEnter ? 1 : enterCombatFrames;
            int effLeave = fastLeave ? 1 : leaveCombatFrames;

            boolean previous = combatHudActive;
            if (hudLooksPresent) {
                negativeStreak = 0;
                if (++positiveStreak >= effEnter) {
                    combatHudActive = true;
                    hasEverDetectedHud = true;
                }
            } else {
                positiveStreak = 0;
                if (++negativeStreak >= effLeave) {
                    combatHudActive = false;
                }
            }
            return combatHudActive != previous;
        }

        private void measureBottomAnchor(ByteBuffer buf, int xBase, int rowStride, int tilePx) {
            java.util.Arrays.fill(botLumHist, 0);
            int margin = Math.max(1, tilePx / 16);
            int step = Math.max(1, tilePx / 32);
            long sumL = 0L;
            int samples = 0;
            int hiCount = 0;
            for (int y = margin; y < tilePx - margin; y += step) {
                int row = y * rowStride;
                for (int x = margin; x < tilePx - margin; x += step) {
                    int off = row + (xBase + x) * 4;
                    int r = buf.get(off) & 0xFF;
                    int g = buf.get(off + 1) & 0xFF;
                    int b = buf.get(off + 2) & 0xFF;
                    int l = (r * 77 + g * 150 + b * 29) >> 8;
                    sumL += l;
                    botLumHist[l]++;
                    int maxC = Math.max(r, Math.max(g, b));
                    int minC = Math.min(r, Math.min(g, b));
                    if (l >= 150 && (maxC - minC) <= 50) {
                        hiCount++;
                    }
                    samples++;
                }
            }
            if (samples <= 0) {
                lastBotMean = 0f;
                lastBotP95 = 0;
                lastBotHiRatio = 0f;
                return;
            }
            lastBotMean = (float) sumL / samples;
            lastBotHiRatio = (float) hiCount / samples;
            int target = (samples * 95 + 99) / 100;
            int cum = 0;
            int p95 = 255;
            for (int v = 0; v < 256; v++) {
                cum += botLumHist[v];
                if (cum >= target) {
                    p95 = v;
                    break;
                }
            }
            lastBotP95 = p95;
        }

        /**
         * Updates the 5x5 interior luminance fingerprint for slot {@code s} and returns the
         * mean absolute luminance difference [0..255] vs the previous sample (0 if unprimed).
         */
        private float updateAndDiffSlotFingerprint(int s, ByteBuffer buf, int xBase,
                                                   int rowStride, int tilePx) {
            byte[] fp = slotPrevFp[s];
            boolean hadPrev = slotHasPrevFp[s];
            int totalDiff = 0;
            int idx = 0;
            for (int gy = 0; gy < 5; gy++) {
                int y = (tilePx * (2 + gy * 2)) / 12;
                int row = y * rowStride;
                for (int gx = 0; gx < 5; gx++) {
                    int x = (tilePx * (2 + gx * 2)) / 12;
                    int off = row + (xBase + x) * 4;
                    int r = buf.get(off) & 0xFF;
                    int g = buf.get(off + 1) & 0xFF;
                    int b = buf.get(off + 2) & 0xFF;
                    int l = (r * 77 + g * 150 + b * 29) >> 8;
                    if (hadPrev) {
                        totalDiff += Math.abs(l - (fp[idx] & 0xFF));
                    }
                    fp[idx++] = (byte) l;
                }
            }
            return hadPrev ? (float) totalDiff / SLOT_FP_LEN : 0f;
        }

        /**
         * Strict 2D Diablo III circular skill-icon detector:
         *   1. Sharp 2D painted interior edge density (rejects smooth 3D ground / walking NPC cloaks).
         *   2. Dark circular medallion corner rim (D3 Switch icons sit inside a dark iron circular ring;
         *      bare 3D ground/NPCs spill uniform bright pixels straight into the 4 tile corners).
         */
        private static boolean hasStrictIconSignature(ByteBuffer buf, int xBase, int rowStride,
                                                      int tilePx, int margin, int step) {
            long sumL = 0, sumL2 = 0, sumEdge = 0;
            int samples = 0, chromatic = 0, bright = 0, strongEdges = 0;
            int d = Math.max(2, step);
            int maxCoord = tilePx - margin - d;
            for (int y = margin; y < maxCoord; y += step) {
                int row = y * rowStride;
                int rowD = (y + d) * rowStride;
                for (int x = margin; x < maxCoord; x += step) {
                    int off = row + (xBase + x) * 4;
                    int r = buf.get(off) & 0xFF;
                    int g = buf.get(off + 1) & 0xFF;
                    int b = buf.get(off + 2) & 0xFF;
                    int l = (r * 77 + g * 150 + b * 29) >> 8;
                    sumL += l;
                    sumL2 += (long) l * l;
                    if (l >= 48) bright++;
                    int maxC = Math.max(r, Math.max(g, b));
                    int minC = Math.min(r, Math.min(g, b));
                    if (maxC - minC >= 28 && maxC >= 54) chromatic++;

                    int offR = row + (xBase + x + d) * 4;
                    int lr = ((buf.get(offR) & 0xFF) * 77
                            + (buf.get(offR + 1) & 0xFF) * 150
                            + (buf.get(offR + 2) & 0xFF) * 29) >> 8;
                    int offB = rowD + (xBase + x) * 4;
                    int lb = ((buf.get(offB) & 0xFF) * 77
                            + (buf.get(offB + 1) & 0xFF) * 150
                            + (buf.get(offB + 2) & 0xFF) * 29) >> 8;
                    int edge = Math.abs(l - lr) + Math.abs(l - lb);
                    sumEdge += edge;
                    if (edge >= 32) strongEdges++;
                    samples++;
                }
            }
            if (samples <= 0) return false;
            float mean = (float) sumL / samples;
            float variance = (float) sumL2 / samples - mean * mean;
            float stdDev = (float) Math.sqrt(Math.max(0f, variance));
            float meanEdge = (float) sumEdge / samples;

            boolean hasSharpArt = stdDev >= 22f
                    && meanEdge >= 16f
                    && strongEdges >= samples / 5
                    && ((mean >= 24f && bright >= samples / 6)
                        || (mean >= 20f && chromatic >= samples / 8));
            if (!hasSharpArt) return false;

            int cOff = Math.max(1, tilePx / 16);
            int cHi = tilePx - 1 - cOff;
            int darkCorners = 0;
            int[] cxs = {cOff, cHi, cOff, cHi};
            int[] cys = {cOff, cOff, cHi, cHi};
            for (int k = 0; k < 4; k++) {
                int off = cys[k] * rowStride + (xBase + cxs[k]) * 4;
                int cl = ((buf.get(off) & 0xFF) * 77
                        + (buf.get(off + 1) & 0xFF) * 150
                        + (buf.get(off + 2) & 0xFF) * 29) >> 8;
                if (cl <= 68) darkCorners++;
            }
            return darkCorners >= 3;
        }

        /** Looser retention check for already-confirmed equipped icons during dark cooldown sweeps. */
        private static boolean hasLooseIconTexture(ByteBuffer buf, int xBase, int rowStride,
                                                   int tilePx, int margin, int step) {
            long sumL = 0, sumL2 = 0, sumEdge = 0;
            int samples = 0, chromatic = 0, bright = 0;
            int d = Math.max(2, step);
            int maxCoord = tilePx - margin - d;
            for (int y = margin; y < maxCoord; y += step) {
                int row = y * rowStride;
                int rowD = (y + d) * rowStride;
                for (int x = margin; x < maxCoord; x += step) {
                    int off = row + (xBase + x) * 4;
                    int r = buf.get(off) & 0xFF;
                    int g = buf.get(off + 1) & 0xFF;
                    int b = buf.get(off + 2) & 0xFF;
                    int l = (r * 77 + g * 150 + b * 29) >> 8;
                    sumL += l;
                    sumL2 += (long) l * l;
                    if (l >= 40) bright++;
                    int maxC = Math.max(r, Math.max(g, b));
                    int minC = Math.min(r, Math.min(g, b));
                    if (maxC - minC >= 24 && maxC >= 48) chromatic++;
                    int offR = row + (xBase + x + d) * 4;
                    int lr = ((buf.get(offR) & 0xFF) * 77
                            + (buf.get(offR + 1) & 0xFF) * 150
                            + (buf.get(offR + 2) & 0xFF) * 29) >> 8;
                    int offB = rowD + (xBase + x) * 4;
                    int lb = ((buf.get(offB) & 0xFF) * 77
                            + (buf.get(offB + 1) & 0xFF) * 150
                            + (buf.get(offB + 2) & 0xFF) * 29) >> 8;
                    sumEdge += Math.abs(l - lr) + Math.abs(l - lb);
                    samples++;
                }
            }
            if (samples <= 0) return false;
            float mean = (float) sumL / samples;
            float variance = (float) sumL2 / samples - mean * mean;
            float stdDev = (float) Math.sqrt(Math.max(0f, variance));
            float meanEdge = (float) sumEdge / samples;
            return meanEdge >= 12f
                    && ((mean >= 20f && stdDev >= 16f && bright >= samples / 8)
                        || (mean >= 18f && stdDev >= 13f && chromatic >= samples / 10));
        }

        /** Matches Switch D3's vivid crimson health bar (avg RGB ~164,11,10) & potion liquid. */
        private static float measureCrimsonRatio(ByteBuffer buf, int xBase, int rowStride,
                                                 int tilePx, int margin, int step) {
            int hits = 0, samples = 0;
            for (int y = margin; y < tilePx - margin; y += step) {
                int row = y * rowStride;
                for (int x = margin; x < tilePx - margin; x += step) {
                    int off = row + (xBase + x) * 4;
                    int r = buf.get(off) & 0xFF;
                    int g = buf.get(off + 1) & 0xFF;
                    int b = buf.get(off + 2) & 0xFF;
                    if (r > 110 && (r - g) > 70 && (r - b) > 70) {
                        hits++;
                    }
                    samples++;
                }
            }
            return samples > 0 ? (float) hits / samples : 0f;
        }

        private static float measureChromaRatio(ByteBuffer buf, int xBase, int rowStride,
                                                int tilePx, int margin, int step) {
            int hits = 0, samples = 0;
            for (int y = margin; y < tilePx - margin; y += step) {
                int row = y * rowStride;
                for (int x = margin; x < tilePx - margin; x += step) {
                    int off = row + (xBase + x) * 4;
                    int r = buf.get(off) & 0xFF;
                    int g = buf.get(off + 1) & 0xFF;
                    int b = buf.get(off + 2) & 0xFF;
                    int maxC = Math.max(r, Math.max(g, b));
                    int minC = Math.min(r, Math.min(g, b));
                    if (maxC >= 60 && maxC - minC >= 30) {
                        hits++;
                    }
                    samples++;
                }
            }
            return samples > 0 ? (float) hits / samples : 0f;
        }
    }
}
