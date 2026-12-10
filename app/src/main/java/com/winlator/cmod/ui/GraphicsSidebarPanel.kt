package com.winlator.cmod.ui

import androidx.compose.animation.core.tween
import androidx.compose.animation.core.animateDpAsState
import com.winlator.cmod.R
import com.winlator.cmod.ui.theme.RevealSection
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import kotlin.math.roundToInt

// ---------- Graphics panel ----------

// Indices match the original Spinners' positions exactly (upscalerModeIndex: SGSR/SGSR+/
// Lanczos2/ColorBoost, postFxModeIndex: None/DLS/CRT/HDR/Natural, reshadeEffectIndex: the
// 12-entry ReShade list) so Java's existing mapping tables can be reused unchanged.
data class GraphicsPanelState(
    val fpsLimit: Int,
    val upscalerEnabled: Boolean,
    val upscalerModeIndex: Int,
    val sharpnessPercent: Int,
    val postFxModeIndex: Int,
    val reshadeEffectIndex: Int,
    val reshadeStrengthPercent: Int,
    // GPU Turbo row: shown only when the container/shortcut option is on and the GPU is an Adreno.
    val gpuTurboVisible: Boolean,
    val gpuTurboEnabled: Boolean,
    val aifg: AifgPanelState
)

private val AIFG_MULTIPLIERS = 2..4
private val AIFG_MULTIPLIER_LABELS = AIFG_MULTIPLIERS.map { "${it}×" }
private const val AIFG_TARGET_MAX = 240
private val AIFG_MOTION_RESOLUTION = 20..100

class AifgPanelState(
    enabled: Boolean,
    initialTargetRate: Int,
    multiplier: Int,
    flowScale: Int,
    savedTargetFps: Int
) {
    companion object {
        const val DEFAULT_TARGET_FPS = 120
        const val DEFAULT_MOTION_RESOLUTION = 60
    }

    var enabled by mutableStateOf(enabled)
    var targetMode by mutableStateOf(initialTargetRate != 0)
    var multiplier by mutableStateOf(multiplier.coerceIn(AIFG_MULTIPLIERS))
    var flowScale by mutableStateOf(
        if (flowScale > 0) flowScale.coerceIn(AIFG_MOTION_RESOLUTION) else DEFAULT_MOTION_RESOLUTION
    )
    var targetFps by mutableStateOf(
        (if (targetMode) initialTargetRate else savedTargetFps).coerceIn(0, AIFG_TARGET_MAX)
    )

    // Keep the stored and native values: 0 selects a multiplier, -1 follows the display.
    val targetRate: Int
        get() = when {
            !targetMode -> 0
            targetFps == 0 -> -1
            else -> targetFps
        }
}

interface GraphicsPanelCallbacks {
    fun onFpsLimitChanged(fps: Int)
    fun onUpscalerToggled(enabled: Boolean)
    fun onUpscalerModeChanged(index: Int)
    fun onSharpnessChanged(percent: Int)
    fun onSharpnessCommitted(percent: Int)
    fun onPostFxModeChanged(index: Int)
    fun onReshadeEffectChanged(index: Int)
    fun onReshadeStrengthChanged(percent: Int)
    fun onGpuTurboChanged(enabled: Boolean)
    fun onAifgChanged(motionResolutionChanged: Boolean)
}

object GraphicsSidebarPanelHost {
    @JvmStatic
    fun attach(
        sidebar: IngameSidebarController,
        panelId: Int,
        state: GraphicsPanelState,
        callbacks: GraphicsPanelCallbacks
    ) {
        sidebar.setPanel(panelId) { GraphicsSidebarPanel(state, callbacks) }
    }
}

// Index = filterMode - 2 (saved/native numbering, never reorder). The former FSR mode (mode 3)
// is now labelled SGSR+; NIS (mode 7) was removed. UPSCALER_DISPLAY_ORDER shows SGSR+ between
// SGSR and SGSR HQ.
private val UPSCALER_LABELS = listOf("SGSR", "SGSR+", "Lanczos 2", "Color Boost", "SGSR HQ")
private val UPSCALER_DISPLAY_ORDER = listOf(0, 1, 4, 2, 3)
private val POSTFX_LABELS = listOf("None", "DLS", "CRT", "HDR", "Natural")
// First 12 entries (indices 0-11) map 1:1 to window_postfx.frag effectId 0,10..20 via
// XServerDisplayActivity's effectModes[] table. The last 5 (indices 12-16) were previously
// implemented in the shader (applyVibrance/Curves/CASLite/Technicolor/Levels, effectId 5-9) but
// never wired to any picker - added here so they're reachable; effectModes[] must stay in sync.
private val RESHADE_EFFECTS = listOf(
    "Off", "Game Clarity", "Cinematic", "Vivid", "Competitive", "Adaptive Sharpen",
    "Filmic", "Arcade", "Retro CRT", "Upscale Sharp", "Pixel Clean", "Anime Edge",
    "Vibrance", "Curves", "CAS Lite", "Technicolor", "Levels"
)

private const val FPS_STEP = 5
private const val FPS_SLIDER_MAX = 120
private const val FPS_CUSTOM_DEFAULT = 120
private const val FPS_CUSTOM_MAX = 1000

@Composable
private fun GraphicsSidebarPanel(
    state: GraphicsPanelState,
    callbacks: GraphicsPanelCallbacks
) {
    var upscalerEnabled by remember { mutableStateOf(state.upscalerEnabled) }
    var upscalerIndex by remember { mutableStateOf(state.upscalerModeIndex) }
    var sharpness by remember { mutableStateOf(state.sharpnessPercent) }
    var postFxIndex by remember { mutableStateOf(state.postFxModeIndex) }
    var reshadeIndex by remember { mutableStateOf(state.reshadeEffectIndex) }
    var reshadeStrength by remember { mutableStateOf(state.reshadeStrengthPercent) }
    var gpuTurbo by remember { mutableStateOf(state.gpuTurboEnabled) }
    // Same visibility rule as the original updateSharpnessVis(): shown while Super Resolution
    // is on (any upscaler mode — SGSR/SGSR+/SGSR HQ/Lanczos2/Color Boost all read pc.sharpness
    // in their own shader) OR the Post Effect picker is set to DLS (index 1), since DLS also
    // reads it. Under an upscaler DLS no longer sharpens (contrast/saturation only), so the
    // slider drives a single sharpening stage.
    val sharpnessVisible = upscalerEnabled || postFxIndex == 1

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 4.dp)
    ) {
        SidebarPanelTitle(uiStr(R.string.ui_rendering))

        FpsLimiterCard(
            initialFps = state.fpsLimit,
            onFpsChanged = callbacks::onFpsLimitChanged
        )

        SidebarGap()
        SidebarCard {
            SidebarInlineToggle(
                label = uiStr(R.string.ui_super_resolution),
                checked = upscalerEnabled,
                onCheckedChange = {
                    upscalerEnabled = it
                    if (it && reshadeIndex > 0) {
                        reshadeIndex = 0
                        callbacks.onReshadeEffectChanged(0)
                    }
                    callbacks.onUpscalerToggled(it)
                }
            )
            RevealSection(visible = upscalerEnabled) {
                Spacer(Modifier.height(8.dp))
                SidebarDropdownField(
                    caption = uiStr(R.string.ui_upscaler_mode),
                    options = UPSCALER_DISPLAY_ORDER.map { UPSCALER_LABELS[it] },
                    selectedIndex = UPSCALER_DISPLAY_ORDER.indexOf(upscalerIndex).coerceAtLeast(0),
                    onSelect = {
                        val mode = UPSCALER_DISPLAY_ORDER[it]
                        upscalerIndex = mode
                        callbacks.onUpscalerModeChanged(mode)
                    }
                )
            }
            RevealSection(visible = sharpnessVisible) {
                Spacer(Modifier.height(12.dp))
                var sharpnessDraft by remember(sharpnessVisible) { mutableStateOf(sharpness.toFloat()) }
                SidebarSlider(
                    label = uiStr(R.string.ui_sharpness),
                    valueText = "$sharpness%",
                    value = sharpnessDraft,
                    onValueChange = {
                        sharpnessDraft = it
                        sharpness = it.toInt()
                        callbacks.onSharpnessChanged(it.toInt())
                    },
                    onValueChangeFinished = { callbacks.onSharpnessCommitted(sharpnessDraft.toInt()) },
                    valueRange = 0f..100f
                )
            }
            val postFxGap by animateDpAsState(if (sharpnessVisible) 4.dp else 12.dp, tween(260), label = "postFxGap")
            Spacer(Modifier.height(postFxGap))
            SidebarDropdownField(
                caption = uiStr(R.string.ui_post_effect),
                options = POSTFX_LABELS,
                selectedIndex = postFxIndex,
                onSelect = {
                    postFxIndex = it
                    if (reshadeIndex > 0) {
                        reshadeIndex = 0
                        callbacks.onReshadeEffectChanged(0)
                    }
                    callbacks.onPostFxModeChanged(it)
                }
            )
        }

        SidebarGap()
        SidebarCard {
            SidebarSectionTitle("ReShade")
            Spacer(Modifier.height(10.dp))
            SidebarDropdownField(
                caption = uiStr(R.string.ui_effect),
                options = RESHADE_EFFECTS,
                selectedIndex = reshadeIndex,
                onSelect = { index ->
                    reshadeIndex = index
                    // Picking a real effect (index > 0) force-disables Super Resolution and
                    // resets Post Effect to None, since all three drive the same renderer
                    // filter/post-fx state and only one can be active at a time.
                    if (index > 0) {
                        if (upscalerEnabled) {
                            upscalerEnabled = false
                            callbacks.onUpscalerToggled(false)
                        }
                        if (postFxIndex != 0) {
                            postFxIndex = 0
                            callbacks.onPostFxModeChanged(0)
                        }
                    }
                    callbacks.onReshadeEffectChanged(index)
                }
            )
            RevealSection(visible = reshadeIndex > 0) {
                Spacer(Modifier.height(12.dp))
                SidebarSlider(
                    label = uiStr(R.string.ui_strength),
                    valueText = "$reshadeStrength%",
                    value = reshadeStrength.toFloat(),
                    onValueChange = {
                        reshadeStrength = it.toInt()
                        callbacks.onReshadeStrengthChanged(it.toInt())
                    },
                    valueRange = 0f..100f
                )
            }
        }

        SidebarGap()
        AifgCard(state.aifg, callbacks::onAifgChanged)

        if (state.gpuTurboVisible) {
            SidebarGap()
            SidebarCard {
                SidebarInlineToggle(
                    label = uiStr(R.string.ui_gpu_turbo),
                    checked = gpuTurbo,
                    onCheckedChange = {
                        gpuTurbo = it
                        callbacks.onGpuTurboChanged(it)
                    }
                )
            }
        }

        // Settings on this panel are saved as they change (per shortcut, or to the container when
        // launched without one) — there's no separate "Save Preset" step.
    }
}

@Composable
private fun AifgCard(state: AifgPanelState, onChanged: (motionResolutionChanged: Boolean) -> Unit) {
    val focusManager = LocalFocusManager.current
    val targetIndex = AIFG_MULTIPLIER_LABELS.size
    var targetText by remember(state) { mutableStateOf(state.targetFps.toString()) }

    fun commitTarget(): Boolean {
        val fps = targetText.toIntOrNull()?.coerceIn(0, AIFG_TARGET_MAX) ?: state.targetFps
        targetText = fps.toString()
        if (fps == state.targetFps) return false
        state.targetFps = fps
        return true
    }

    fun pushSettings(motionResolutionChanged: Boolean = false) {
        commitTarget()
        onChanged(motionResolutionChanged)
    }

    SidebarCard {
        SidebarSectionTitle(uiStr(R.string.ui_frame_generation))
        Spacer(Modifier.height(10.dp))
        SidebarInlineToggle(
            label = uiStr(R.string.ui_aifg_frame_generator),
            checked = state.enabled,
            onCheckedChange = {
                state.enabled = it
                pushSettings()
                if (!it) focusManager.clearFocus()
            }
        )
        RevealSection(visible = state.enabled) {
            Spacer(Modifier.height(8.dp))
            var motionScaleDraft by remember(state, state.flowScale) { mutableStateOf(state.flowScale.toFloat()) }
            SidebarSlider(
                label = uiStr(R.string.ui_aifg_motion_resolution),
                valueText = "${motionScaleDraft.roundToInt()}%",
                value = motionScaleDraft,
                onValueChange = { motionScaleDraft = it },
                onValueChangeFinished = {
                    state.flowScale = motionScaleDraft.roundToInt()
                    pushSettings(motionResolutionChanged = true)
                },
                valueRange = AIFG_MOTION_RESOLUTION.first.toFloat()..AIFG_MOTION_RESOLUTION.last.toFloat()
            )
            Spacer(Modifier.height(12.dp))
            SidebarDropdownField(
                caption = uiStr(R.string.ui_aifg_mode),
                options = AIFG_MULTIPLIER_LABELS + uiStr(R.string.ui_aifg_target),
                selectedIndex = if (state.targetMode) targetIndex else state.multiplier - AIFG_MULTIPLIERS.first,
                onSelect = {
                    state.targetMode = it == targetIndex
                    if (!state.targetMode) state.multiplier = it + AIFG_MULTIPLIERS.first
                    pushSettings()
                    if (!state.targetMode) focusManager.clearFocus()
                }
            )
            RevealSection(visible = state.targetMode) {
                Spacer(Modifier.height(10.dp))
                AifgTargetField(
                    text = targetText,
                    onTextChange = { targetText = it },
                    onCommit = { if (commitTarget()) onChanged(false) }
                )
            }
        }
    }
}

@Composable
private fun AifgTargetField(text: String, onTextChange: (String) -> Unit, onCommit: () -> Unit) {
    val focusManager = LocalFocusManager.current
    var focused by remember { mutableStateOf(false) }

    DisposableEffect(Unit) {
        onDispose { if (focused) SidebarTextInputFocus.active = false }
    }

    OutlinedTextField(
        value = text,
        onValueChange = { onTextChange(it.filter(Char::isDigit).take(4)) },
        singleLine = true,
        label = { Text(uiStr(R.string.ui_aifg_target_fps)) },
        suffix = { Text("FPS") },
        supportingText = { Text(uiStr(R.string.ui_aifg_target_fps_hint)) },
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number, imeAction = ImeAction.Done),
        keyboardActions = KeyboardActions(onDone = {
            onCommit()
            focusManager.clearFocus()
        }),
        modifier = Modifier.fillMaxWidth().onFocusChanged { focus ->
            if (focus.isFocused != focused) {
                focused = focus.isFocused
                SidebarTextInputFocus.active = focused
                if (!focused) onCommit()
            }
        }
    )
}

@Composable
private fun FpsLimiterCard(
    initialFps: Int,
    onFpsChanged: (Int) -> Unit
) {
    val customPosition = FPS_SLIDER_MAX / FPS_STEP + 1
    val initialPosition = when {
        initialFps <= 0 -> 0
        initialFps > FPS_SLIDER_MAX || initialFps % FPS_STEP != 0 -> customPosition
        else -> initialFps / FPS_STEP
    }
    var position by remember { mutableStateOf(initialPosition) }
    var customText by remember {
        mutableStateOf((if (initialPosition == customPosition) initialFps else FPS_CUSTOM_DEFAULT).toString())
    }
    // Last value handed to onFpsChanged, so the same limit isn't re-saved (shortcut.saveData()
    // writes to disk) on every slider release or keystroke that doesn't change it.
    var applied by remember { mutableStateOf(initialFps.coerceAtLeast(0)) }
    val focusManager = LocalFocusManager.current

    fun presetLimit() = position * FPS_STEP

    fun commitCustomValue(): Int {
        val limit = customText.toIntOrNull()?.takeIf { it > 0 }?.coerceAtMost(FPS_CUSTOM_MAX)
            ?: applied.takeIf { it > 0 }
            ?: FPS_CUSTOM_DEFAULT
        customText = limit.toString()
        return limit
    }

    fun apply() {
        val limit = if (position == customPosition) commitCustomValue() else presetLimit()
        if (limit != applied) {
            applied = limit
            onFpsChanged(limit)
        }
    }

    // While the field has focus the Activity must hand key events to the IME/text field instead
    // of the X server keyboard; reset on dispose so a torn-down panel can't leave it stuck.
    DisposableEffect(Unit) {
        onDispose { SidebarTextInputFocus.active = false }
    }

    SidebarCard {
        SidebarSlider(
            label = uiStr(R.string.ui_fps_limit),
            valueText = when {
                position <= 0 -> uiStr(R.string.ui_off)
                position == customPosition -> uiStr(R.string.ui_custom)
                else -> "${presetLimit()} FPS"
            },
            value = position.toFloat(),
            onValueChange = {
                val nextPosition = it.roundToInt().coerceIn(0, customPosition)
                if (position == customPosition && nextPosition != position) commitCustomValue()
                position = nextPosition
            },
            onValueChangeFinished = { apply() },
            valueRange = 0f..customPosition.toFloat()
        )
        RevealSection(visible = position == customPosition) {
            Spacer(Modifier.height(10.dp))
            OutlinedTextField(
                value = customText,
                // Only edit the text here. Applying per keystroke would briefly cap the game at
                // 1 FPS, then 12, ... while typing "120", and save to disk each time.
                onValueChange = { text -> customText = text.filter(Char::isDigit).take(4) },
                singleLine = true,
                label = { Text(uiStr(R.string.ui_max_fps)) },
                suffix = { Text("FPS") },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number, imeAction = ImeAction.Done),
                keyboardActions = KeyboardActions(onDone = { focusManager.clearFocus() }),
                modifier = Modifier
                    .fillMaxWidth()
                    .onFocusChanged { focus ->
                        val wasActive = SidebarTextInputFocus.active
                        SidebarTextInputFocus.active = focus.isFocused
                        if (wasActive && !focus.isFocused && position == customPosition) apply()
                    }
            )
        }
    }
}

/**
 * True while a text field inside the in-game sidebar has focus. XServerDisplayActivity checks it
 * in dispatchKeyEvent: otherwise digit/backspace key events from the numeric IME are consumed by
 * the X server keyboard and never reach the field.
 */
object SidebarTextInputFocus {
    @JvmField
    @Volatile
    var active: Boolean = false
}
