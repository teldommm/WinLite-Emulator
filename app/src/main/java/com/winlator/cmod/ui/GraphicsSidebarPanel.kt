package com.winlator.cmod.ui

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

data class GraphicsPanelState(
    val fpsLimit: Int,
    val upscalerEnabled: Boolean,
    val upscalerMode: Int,
    val sharpnessPercent: Int,
    val postEffect: Int,
    val effectStrengthPercent: Int,
    val lsfg: LsfgPanelState
)

private val LSFG_MULTIPLIER_LABELS = listOf("2×", "3×", "4×")
// Motion estimation scale in percent, using the Ludashi LSFG presets.
private const val LSFG_DEFAULT_QUALITY = 70
private val LSFG_QUALITIES = listOf(40, 50, LSFG_DEFAULT_QUALITY, 100)
private const val LSFG_TARGET_MAX = 165

class LsfgPanelState(
    enabled: Boolean,
    initialTargetRate: Int,
    multiplier: Int,
    flowScale: Int,
    savedTargetFps: Int
) {
    companion object {
        const val DEFAULT_TARGET_FPS = 120
    }

    var enabled by mutableStateOf(enabled)
    var targetMode by mutableStateOf(initialTargetRate != 0)
    var multiplier by mutableStateOf(multiplier.coerceIn(2, 4))
    var flowScale by mutableStateOf(flowScale.takeIf { it in LSFG_QUALITIES } ?: LSFG_DEFAULT_QUALITY)
    var targetFps by mutableStateOf(
        (if (targetMode) initialTargetRate else savedTargetFps).coerceIn(0, LSFG_TARGET_MAX)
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
    fun onUpscalerModeChanged(mode: Int)
    fun onSharpnessChanged(percent: Int)
    fun onSharpnessCommitted(percent: Int)
    fun onPostEffectChanged(effect: Int)
    fun onEffectStrengthChanged(percent: Int)
    fun onEffectStrengthCommitted(percent: Int)
    fun onLsfgChanged(qualitySelected: Boolean)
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

private const val FIRST_UPSCALER_MODE = 2
private val UPSCALERS = listOf("SGSR", "SGSR+", "SGSR HQ")
// The list index is the effect ID sent to the Vulkan shaders.
private val POST_EFFECTS = listOf(
    "Off", "DLS", "HDR", "Natural", "Game Clarity", "Cinematic", "Vivid", "Competitive",
    "Filmic", "Arcade", "Anime Edge", "Vibrance", "Curves", "Technicolor", "Levels", "Color Boost"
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
    var upscalerMode by remember { mutableStateOf(state.upscalerMode) }
    var sharpness by remember { mutableStateOf(state.sharpnessPercent) }
    var effect by remember { mutableStateOf(state.postEffect) }
    var effectStrength by remember { mutableStateOf(state.effectStrengthPercent) }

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
                    callbacks.onUpscalerToggled(it)
                }
            )
            RevealSection(visible = upscalerEnabled) {
                Spacer(Modifier.height(8.dp))
                SidebarDropdownField(
                    caption = uiStr(R.string.ui_upscaler_mode),
                    options = UPSCALERS,
                    selectedIndex = upscalerMode - FIRST_UPSCALER_MODE,
                    onSelect = { index ->
                        upscalerMode = index + FIRST_UPSCALER_MODE
                        callbacks.onUpscalerModeChanged(upscalerMode)
                    }
                )
            }
            RevealSection(visible = upscalerEnabled) {
                Spacer(Modifier.height(12.dp))
                var sharpnessDraft by remember(upscalerEnabled) { mutableStateOf(sharpness.toFloat()) }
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
        }

        SidebarGap()
        SidebarCard {
            SidebarSectionTitle(uiStr(R.string.ui_post_effect))
            Spacer(Modifier.height(10.dp))
            SidebarDropdownField(
                caption = uiStr(R.string.ui_effect),
                options = POST_EFFECTS,
                selectedIndex = effect,
                onSelect = { index ->
                    effect = index
                    callbacks.onPostEffectChanged(effect)
                }
            )
            RevealSection(visible = effect in 1 until POST_EFFECTS.size) {
                Spacer(Modifier.height(12.dp))
                SidebarSlider(
                    label = uiStr(R.string.ui_strength),
                    valueText = "$effectStrength%",
                    value = effectStrength.toFloat(),
                    onValueChange = {
                        effectStrength = it.toInt()
                        callbacks.onEffectStrengthChanged(effectStrength)
                    },
                    onValueChangeFinished = { callbacks.onEffectStrengthCommitted(effectStrength) },
                    valueRange = 0f..100f
                )
            }
        }

        SidebarGap()
        LsfgCard(state.lsfg, callbacks::onLsfgChanged)

        // Settings on this panel are saved as they change (per shortcut, or to the container when
        // launched without one) — there's no separate "Save Preset" step.
    }
}

@Composable
private fun LsfgCard(state: LsfgPanelState, onChanged: (qualitySelected: Boolean) -> Unit) {
    val focusManager = LocalFocusManager.current
    val targetIndex = LSFG_MULTIPLIER_LABELS.size
    var targetText by remember(state) { mutableStateOf(state.targetFps.toString()) }

    fun commitTarget(): Boolean {
        val fps = targetText.toIntOrNull()?.coerceIn(0, LSFG_TARGET_MAX) ?: state.targetFps
        targetText = fps.toString()
        if (fps == state.targetFps) return false
        state.targetFps = fps
        return true
    }

    fun pushSettings(qualitySelected: Boolean = false) {
        commitTarget()
        onChanged(qualitySelected)
    }

    SidebarCard {
        SidebarSectionTitle(uiStr(R.string.ui_frame_generation))
        Spacer(Modifier.height(10.dp))
        SidebarInlineToggle(
            label = uiStr(R.string.ui_lsfg_frame_generator),
            checked = state.enabled,
            onCheckedChange = {
                state.enabled = it
                pushSettings()
                if (!it) focusManager.clearFocus()
            }
        )
        RevealSection(visible = state.enabled) {
            Spacer(Modifier.height(8.dp))
            SidebarDropdownField(
                caption = uiStr(R.string.ui_lsfg_motion_quality),
                options = listOf(
                    uiStr(R.string.ui_lsfg_ultra_performance),
                    uiStr(R.string.performance),
                    uiStr(R.string.ui_lsfg_balanced),
                    uiStr(R.string.ui_lsfg_quality)
                ),
                selectedIndex = LSFG_QUALITIES.indexOf(state.flowScale),
                onSelect = {
                    state.flowScale = LSFG_QUALITIES[it]
                    pushSettings(qualitySelected = true)
                }
            )
            Spacer(Modifier.height(12.dp))
            SidebarDropdownField(
                caption = uiStr(R.string.ui_lsfg_mode),
                options = LSFG_MULTIPLIER_LABELS + uiStr(R.string.ui_lsfg_target),
                selectedIndex = if (state.targetMode) targetIndex else state.multiplier - 2,
                onSelect = {
                    state.targetMode = it == targetIndex
                    if (!state.targetMode) state.multiplier = it + 2
                    pushSettings()
                    if (!state.targetMode) focusManager.clearFocus()
                }
            )
            RevealSection(visible = state.targetMode) {
                Spacer(Modifier.height(10.dp))
                LsfgTargetField(
                    text = targetText,
                    onTextChange = { targetText = it },
                    onCommit = { if (commitTarget()) onChanged(false) }
                )
            }
        }
    }
}

@Composable
private fun LsfgTargetField(text: String, onTextChange: (String) -> Unit, onCommit: () -> Unit) {
    val focusManager = LocalFocusManager.current
    var focused by remember { mutableStateOf(false) }

    DisposableEffect(Unit) {
        onDispose { if (focused) SidebarTextInputFocus.active = false }
    }

    OutlinedTextField(
        value = text,
        onValueChange = { onTextChange(it.filter(Char::isDigit).take(4)) },
        singleLine = true,
        label = { Text(uiStr(R.string.ui_lsfg_target_fps)) },
        suffix = { Text("FPS") },
        supportingText = { Text(uiStr(R.string.ui_lsfg_target_fps_hint)) },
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
