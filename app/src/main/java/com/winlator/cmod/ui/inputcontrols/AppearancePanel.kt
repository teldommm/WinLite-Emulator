package com.winlator.cmod.ui.inputcontrols

import android.graphics.Color as AndroidColor
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedContentTransitionScope
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.Crossfade
import androidx.compose.animation.SizeTransform
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.expandHorizontally
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkHorizontally
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.unit.dp
import com.winlator.cmod.R
import com.winlator.cmod.inputcontrols.ControlAppearance.Layer
import com.winlator.cmod.ui.theme.DialogButtonTone
import com.winlator.cmod.ui.theme.RevealSection
import com.winlator.cmod.ui.theme.SlidingPillHost
import com.winlator.cmod.ui.theme.TablerIcons
import com.winlator.cmod.ui.theme.ThemedDialogActionRow
import com.winlator.cmod.ui.theme.ThemedDialogButton
import com.winlator.cmod.ui.theme.WinZMotion
import com.winlator.cmod.ui.theme.accentSliderColors
import com.winlator.cmod.ui.theme.controlAccentColor
import com.winlator.cmod.ui.theme.rememberSlidingPillState
import com.winlator.cmod.ui.theme.slidingPillTarget
import com.winlator.cmod.ui.theme.tabularNumbers
import com.winlator.cmod.ui.uiStr
import kotlin.math.roundToInt

private fun Layer.title(): String = uiStr(when (this) {
    Layer.FILL -> R.string.ui_fill_color
    Layer.SYMBOL -> R.string.ui_symbol_color
    Layer.OUTLINE -> R.string.ui_control_outline
    Layer.PRESSED_FILL -> R.string.ui_pressed_fill
    Layer.PRESSED_SYMBOL -> R.string.ui_pressed_symbol
    Layer.PRESSED_OUTLINE -> R.string.ui_pressed_outline
    Layer.STICK_CAP -> R.string.ui_stick_cap
    Layer.STICK_CAP_OUTLINE -> R.string.ui_stick_cap_outline
    Layer.HELD_STICK_CAP -> R.string.ui_held_stick_cap
    Layer.HELD_STICK_CAP_OUTLINE -> R.string.ui_held_stick_cap_outline
})

private val idleLayers = listOf(Layer.FILL, Layer.SYMBOL, Layer.OUTLINE)
private val pressedLayers = listOf(Layer.PRESSED_FILL, Layer.PRESSED_SYMBOL, Layer.PRESSED_OUTLINE)
private val stickLayers = listOf(Layer.STICK_CAP, Layer.STICK_CAP_OUTLINE, Layer.HELD_STICK_CAP, Layer.HELD_STICK_CAP_OUTLINE)

internal fun AnimatedContentTransitionScope<*>.editorPageTransition(forward: Boolean) = (
    (fadeIn(WinZMotion.enter()) + slideInHorizontally(WinZMotion.enter()) { width ->
        if (forward) width / 12 else -width / 12
    }) togetherWith
        (fadeOut(WinZMotion.exit()) + slideOutHorizontally(WinZMotion.exit()) { width ->
            if (forward) -width / 12 else width / 12
        })
).using(SizeTransform(sizeAnimationSpec = { _, _ -> WinZMotion.standard() }))

@Composable
internal fun ColumnScope.AppearancePanelContent(
    entireProfile: Boolean,
    showStick: Boolean,
    showSymbol: Boolean,
    layer: Layer?,
    pressed: Boolean,
    playOpacity: Float,
    getColor: (Layer) -> Int,
    hasOverride: (Layer) -> Boolean,
    onEditLayer: (Layer) -> Unit,
    onPressed: (Boolean) -> Unit,
    onPreviewColor: (Int) -> Unit,
    onApplyColor: (Int?) -> Unit,
    onBack: () -> Unit,
    onClose: () -> Unit,
) {
    val inherited = uiStr(if (entireProfile) R.string.ui_default else R.string.ui_color_from_profile)
    var advanced by remember { mutableStateOf(false) }
    val listScroll = rememberScrollState()
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        AnimatedVisibility(
            visible = layer != null || !entireProfile,
            enter = expandHorizontally(WinZMotion.enter(), expandFrom = Alignment.Start) + fadeIn(WinZMotion.enter()),
            exit = shrinkHorizontally(WinZMotion.exit(), shrinkTowards = Alignment.Start) + fadeOut(WinZMotion.exit())
        ) {
            IconButton(onClick = { if (layer != null || !entireProfile) onBack() }, modifier = Modifier.size(36.dp)) {
                Icon(TablerIcons.ArrowLeft, contentDescription = uiStr(R.string.ui_back))
            }
        }
        Crossfade(
            targetState = layer,
            modifier = Modifier.weight(1f),
            animationSpec = WinZMotion.standard(),
            label = "appearance title"
        ) { displayedLayer ->
            Text(
                displayedLayer?.title()
                    ?: uiStr(if (entireProfile) R.string.ui_profile_appearance else R.string.ui_appearance),
                style = MaterialTheme.typography.titleMedium
            )
        }
        IconButton(onClick = onClose, modifier = Modifier.size(36.dp)) {
            Icon(TablerIcons.X, contentDescription = uiStr(R.string.ui_close))
        }
    }

    Row(
        Modifier.fillMaxWidth().padding(top = 4.dp, bottom = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(10.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        PreviewStatePicker(pressed, onPressed)
        Text(
            uiStr(R.string.ui_appearance_preview_opacity, (playOpacity * 100).roundToInt()),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            style = MaterialTheme.typography.labelSmall.tabularNumbers()
        )
    }

    AnimatedContent(
        targetState = layer,
        modifier = Modifier.weight(1f, fill = false),
        transitionSpec = { editorPageTransition(forward = targetState != null) },
        label = "appearance palette"
    ) { displayedLayer ->
        val scroll = if (displayedLayer == null) listScroll else rememberScrollState()
        Column(Modifier.fillMaxWidth().verticalScroll(scroll)) {
            if (displayedLayer != null) {
                val initial = remember(displayedLayer) { getColor(displayedLayer) }
                val canReset = remember(displayedLayer) { hasOverride(displayedLayer) }
                Palette(
                    initial = initial,
                    resetLabel = uiStr(if (entireProfile) R.string.ui_appearance_use_default else R.string.ui_appearance_use_profile),
                    canReset = canReset,
                    onChange = { if (layer == displayedLayer) onPreviewColor(it) },
                    onApply = { if (layer == displayedLayer) onApplyColor(it) }
                )
            } else {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    idleLayers.filter { showSymbol || it != Layer.SYMBOL }.forEach {
                        AppearanceRow(it.title(), getColor(it), if (hasOverride(it)) null else inherited) {
                            if (layer == null) onEditLayer(it)
                        }
                    }
                    AppearanceRow(
                        uiStr(R.string.ui_appearance_advanced),
                        expanded = advanced,
                        onClick = { if (layer == null) advanced = !advanced }
                    )
                }
                RevealSection(visible = advanced) {
                    Column(Modifier.padding(top = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        val layers = if (showStick) pressedLayers + stickLayers else pressedLayers
                        layers.filter { showSymbol || it != Layer.PRESSED_SYMBOL }.forEach {
                            AppearanceRow(it.title(), getColor(it), if (hasOverride(it)) null else inherited) {
                                if (layer == null) onEditLayer(it)
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun PreviewStatePicker(pressed: Boolean, onPressed: (Boolean) -> Unit) {
    val pill = rememberSlidingPillState()
    val accent = controlAccentColor()
    SlidingPillHost(
        state = pill,
        selectedKey = pressed,
        color = MaterialTheme.colorScheme.primaryContainer,
        cornerRadius = 10.dp,
        borderColor = accent,
        modifier = Modifier.selectableGroup().clip(MaterialTheme.shapes.small)
            .background(MaterialTheme.colorScheme.surfaceVariant)
    ) {
        Row(horizontalArrangement = Arrangement.spacedBy(3.dp)) {
            for (option in listOf(false, true)) {
                val selected = pressed == option
                val tint by animateColorAsState(
                    if (selected) accent else MaterialTheme.colorScheme.onSurfaceVariant,
                    animationSpec = WinZMotion.standard(WinZMotion.DurationSelectionTint),
                    label = "preview selection"
                )
                Text(
                    uiStr(if (option) R.string.ui_appearance_pressed else R.string.ui_appearance_idle),
                    modifier = Modifier.slidingPillTarget(pill, option).clip(MaterialTheme.shapes.small)
                        .selectable(selected, role = Role.RadioButton, onClick = { onPressed(option) })
                        .padding(horizontal = 10.dp, vertical = 7.dp),
                    color = tint,
                    style = MaterialTheme.typography.labelLarge
                )
            }
        }
    }
}

@Composable
internal fun AppearanceRow(
    label: String,
    color: Int? = null,
    detail: String? = null,
    expanded: Boolean? = null,
    onClick: () -> Unit
) {
    val shape = MaterialTheme.shapes.small
    val rotation = if (expanded == null) 0f else animateFloatAsState(
        targetValue = if (expanded) 90f else 0f,
        animationSpec = WinZMotion.standard(),
        label = "advanced chevron"
    ).value
    Row(
        Modifier.fillMaxWidth().clip(shape).background(MaterialTheme.colorScheme.surfaceVariant)
            .clickable(role = Role.Button, onClick = onClick).padding(horizontal = 10.dp, vertical = 10.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(label, Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
        if (detail != null) {
            Text(detail, color = MaterialTheme.colorScheme.onSurfaceVariant, style = MaterialTheme.typography.labelSmall)
        }
        if (color != null) {
            ColorSample(color, Modifier.size(21.dp).clip(shape))
        }
        Icon(
            TablerIcons.ChevronRight,
            contentDescription = null,
            tint = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.size(16.dp).rotate(rotation)
        )
    }
}

@Composable
private fun Palette(initial: Int, resetLabel: String, canReset: Boolean, onChange: (Int) -> Unit, onApply: (Int?) -> Unit) {
    val initialHsv = remember(initial) { FloatArray(3).also { AndroidColor.colorToHSV(initial, it) } }
    var hue by remember(initial) { mutableFloatStateOf(initialHsv[0]) }
    var saturation by remember(initial) { mutableFloatStateOf(initialHsv[1]) }
    var value by remember(initial) { mutableFloatStateOf(initialHsv[2]) }
    var alpha by remember(initial) { mutableIntStateOf(AndroidColor.alpha(initial)) }
    var argb by remember(initial) { mutableIntStateOf(initial) }
    var hex by remember(initial) { mutableStateOf(rgbHex(initial)) }
    val validHex = hex.length == 6
    val focusManager = LocalFocusManager.current

    fun updateColor() {
        argb = AndroidColor.HSVToColor(alpha, floatArrayOf(hue, saturation, value))
        hex = rgbHex(argb)
        onChange(argb)
    }

    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        ColorPlane(hue, saturation, value) { x, y ->
            saturation = x
            value = 1f - y
            updateColor()
        }
        HueBar(hue) {
            hue = it * 359.999f
            updateColor()
        }
        ThemedTextField(
            label = "HEX",
            value = hex,
            onValueChange = { input ->
                hex = input.uppercase().filter { it in '0'..'9' || it in 'A'..'F' }.take(6)
                if (hex.length == 6) {
                    argb = (alpha shl 24) or hex.toInt(16)
                    val hsv = FloatArray(3)
                    AndroidColor.colorToHSV(argb, hsv)
                    if (hsv[1] > 0) hue = hsv[0]
                    saturation = hsv[1]
                    value = hsv[2]
                    onChange(argb)
                }
            },
            keyboardOptions = KeyboardOptions(
                capitalization = KeyboardCapitalization.Characters,
                autoCorrectEnabled = false,
                imeAction = ImeAction.Done
            ),
            prefix = { Text("#") },
            trailingIcon = { ColorSample(argb, Modifier.size(24.dp).clip(MaterialTheme.shapes.small)) }
        )
        EditorSlider(
            label = uiStr(R.string.ui_appearance_layer_opacity),
            valueText = "${(alpha * 100f / 255).roundToInt()}%",
            value = alpha.toFloat(),
            range = 0f..255f,
            onValueChange = {
                alpha = it.roundToInt()
                argb = (alpha shl 24) or (argb and 0xffffff)
                onChange(argb)
            }
        )
        ThemedDialogActionRow(single = !canReset) { button ->
            if (canReset) {
                ThemedDialogButton(resetLabel, button) {
                    focusManager.clearFocus()
                    onApply(null)
                }
            }
            ThemedDialogButton(
                uiStr(R.string.ui_apply),
                button,
                tone = DialogButtonTone.Accent,
                enabled = validHex
            ) {
                focusManager.clearFocus()
                onApply(argb)
            }
        }
    }
}

private fun rgbHex(color: Int): String = String.format(java.util.Locale.ROOT, "%06X", color and 0xffffff)

@Composable
private fun ColorPlane(hue: Float, saturation: Float, value: Float, onChange: (Float, Float) -> Unit) {
    val label = uiStr(R.string.ui_appearance_saturation_value)
    Canvas(
        Modifier.fillMaxWidth().height(116.dp).clip(MaterialTheme.shapes.small)
            .semantics { contentDescription = label }.pickColor(onChange)
    ) {
        drawRect(Brush.horizontalGradient(listOf(Color.White, Color.hsv(hue, 1f, 1f))))
        drawRect(Brush.verticalGradient(listOf(Color.Transparent, Color.Black)))
        val point = Offset(size.width * saturation, size.height * (1f - value))
        drawCircle(Color.Black, 7.dp.toPx(), point, style = Stroke(3.dp.toPx()))
        drawCircle(Color.White, 7.dp.toPx(), point, style = Stroke(1.5.dp.toPx()))
    }
}

private val hues = listOf(Color.Red, Color.Yellow, Color.Green, Color.Cyan, Color.Blue, Color.Magenta, Color.Red)

@Composable
private fun HueBar(hue: Float, onChange: (Float) -> Unit) {
    val label = uiStr(R.string.ui_appearance_hue)
    Slider(
        value = hue / 360f,
        onValueChange = onChange,
        modifier = Modifier.fillMaxWidth().semantics { contentDescription = label },
        colors = accentSliderColors(),
        track = {
            Box(
                Modifier.fillMaxWidth().height(8.dp).clip(MaterialTheme.shapes.small)
                    .background(Brush.horizontalGradient(hues))
            )
        }
    )
}

@Composable
private fun Modifier.pickColor(onChange: (Float, Float) -> Unit): Modifier {
    val update by rememberUpdatedState(onChange)
    return pointerInput(Unit) {
        awaitEachGesture {
            val down = awaitFirstDown()
            fun report(point: Offset) {
                update(
                    (point.x / size.width).coerceIn(0f, 1f),
                    (point.y / size.height).coerceIn(0f, 1f)
                )
            }
            report(down.position)
            down.consume()
            do {
                val event = awaitPointerEvent()
                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                report(change.position)
                change.consume()
            } while (change.pressed)
        }
    }
}

@Composable
private fun ColorSample(color: Int, modifier: Modifier) {
    Canvas(modifier) {
        val cell = 5.dp.toPx()
        val columns = (size.width / cell).toInt() + 1
        val rows = (size.height / cell).toInt() + 1
        drawRect(Color(0xffd5d5d5))
        for (row in 0 until rows) {
            for (column in row % 2 until columns step 2) {
                drawRect(Color(0xff969696), Offset(column * cell, row * cell), Size(cell, cell))
            }
        }
        drawRect(Color(color))
    }
}
