package com.winlator.cmod.ui

import android.app.Activity
import android.view.View
import android.view.ViewGroup
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.compose.ui.window.DialogWindowProvider
import com.winlator.cmod.R
import com.winlator.cmod.ui.theme.DialogScrimColor
import com.winlator.cmod.ui.theme.DialogSystemBarsPolicy
import com.winlator.cmod.ui.theme.WinZOverlayTheme
import com.winlator.cmod.ui.theme.WinZShapes
import com.winlator.cmod.ui.theme.controlAccentColor
import com.winlator.cmod.ui.theme.hairlineColor
import com.winlator.cmod.ui.theme.dividerColor
import com.winlator.cmod.ui.theme.TablerIcons
import com.winlator.cmod.ui.theme.WinZMonoFontFamily

// Backing store for DebugDialog's live log stream. append() only grows the list when not
// paused (matches the old LogView.append/DebugDialog.paused gating) — the file write in
// DebugDialog.call() always happens regardless of this flag, same as before.
class DebugLogState {
    var lines: List<String> by mutableStateOf(emptyList())
        private set
    var paused: Boolean by mutableStateOf(false)

    fun append(line: String) {
        if (paused) return
        lines = lines + line
    }

    fun clear() {
        lines = emptyList()
    }
}

object DebugLogDialogHost {
    @JvmStatic
    fun show(activity: Activity, state: DebugLogState, onDismissed: Runnable): View {
        val root = activity.findViewById<ViewGroup>(android.R.id.content)
        val composeView = ComposeView(activity)
        composeView.setContent {
            WinZOverlayTheme {
                val dismiss = {
                    root.removeView(composeView)
                    onDismissed.run()
                }
                var searchOpen by remember { mutableStateOf(false) }
                var query by remember { mutableStateOf("") }
                val closeSearch = {
                    searchOpen = false
                    query = ""
                }
                // A separate window gives the search field keyboard input independently of the game.
                Dialog(
                    onDismissRequest = { if (searchOpen) closeSearch() else dismiss() },
                    properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false)
                ) {
                    DialogSystemBarsPolicy()
                    val window = (LocalView.current.parent as? DialogWindowProvider)?.window
                    LaunchedEffect(window) { window?.setDimAmount(DialogScrimColor.alpha) }
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .imePadding()
                            .clickable(
                                indication = null,
                                interactionSource = remember { MutableInteractionSource() },
                                onClick = dismiss
                            ),
                        contentAlignment = Alignment.Center
                    ) {
                        Surface(
                            modifier = Modifier
                                .fillMaxWidth(0.92f)
                                .fillMaxHeight(if (searchOpen) 0.96f else 0.82f)
                                .clickable(indication = null, interactionSource = remember { MutableInteractionSource() }) {},
                            shape = WinZShapes.ExtraLarge,
                            color = MaterialTheme.colorScheme.surface,
                            border = BorderStroke(1.dp, hairlineColor())
                        ) {
                            DebugLogContent(
                                state = state,
                                searchOpen = searchOpen,
                                query = query,
                                onQueryChange = { query = it },
                                onToggleSearch = { if (searchOpen) closeSearch() else searchOpen = true },
                                onClose = dismiss
                            )
                        }
                    }
                }
            }
        }
        root.addView(
            composeView,
            ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
        )
        return composeView
    }
}

@Composable
private fun DebugLogContent(
    state: DebugLogState,
    searchOpen: Boolean,
    query: String,
    onQueryChange: (String) -> Unit,
    onToggleSearch: () -> Unit,
    onClose: () -> Unit
) {
    val term = query.trim()
    val lines = state.lines
    val visibleLines = remember(lines, term) {
        if (term.isEmpty()) lines else lines.filter { it.contains(term, ignoreCase = true) }
    }
    val liveListState = rememberLazyListState()
    val searchListState = rememberLazyListState()
    val focusRequester = remember { FocusRequester() }
    val keyboard = LocalSoftwareKeyboardController.current

    LaunchedEffect(searchOpen) {
        if (searchOpen) {
            focusRequester.requestFocus()
            keyboard?.show()
        }
    }
    LaunchedEffect(searchOpen, term) {
        if (searchOpen) searchListState.scrollToItem(0)
    }
    LaunchedEffect(searchOpen, lines.size, state.paused) {
        if (!searchOpen && !state.paused && lines.isNotEmpty()) {
            liveListState.animateScrollToItem(lines.lastIndex)
        }
    }

    Column(Modifier.fillMaxSize().padding(horizontal = 16.dp, vertical = if (searchOpen) 8.dp else 16.dp)) {
        Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            if (searchOpen) {
                OutlinedTextField(
                    value = query,
                    onValueChange = onQueryChange,
                    modifier = Modifier.weight(1f).focusRequester(focusRequester),
                    label = { Text(stringResource(R.string.ui_search_logs)) },
                    trailingIcon = if (query.isNotEmpty()) {
                        {
                            IconButton(onClick = { onQueryChange("") }) {
                                Icon(TablerIcons.X, contentDescription = stringResource(R.string.ui_clear_search))
                            }
                        }
                    } else null,
                    shape = WinZShapes.Small,
                    colors = OutlinedTextFieldDefaults.colors(cursorColor = controlAccentColor()),
                    singleLine = true,
                    keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
                    keyboardActions = KeyboardActions(onSearch = { keyboard?.hide() })
                )
            } else {
                Icon(
                    TablerIcons.Bug,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(22.dp)
                )
                Spacer(Modifier.width(8.dp))
                Text(
                    stringResource(R.string.logs),
                    style = MaterialTheme.typography.titleLarge,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.weight(1f)
                )
            }
            IconButton(onClick = {
                if (searchOpen) keyboard?.hide()
                onToggleSearch()
            }) {
                Icon(
                    TablerIcons.Search,
                    contentDescription = stringResource(if (searchOpen) R.string.ui_close_search else R.string.ui_search_logs),
                    tint = if (searchOpen) controlAccentColor() else MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            IconButton(onClick = { state.clear() }) {
                Icon(TablerIcons.Trash, contentDescription = stringResource(R.string.ui_clear_logs), tint = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            IconButton(onClick = { state.paused = !state.paused }) {
                Icon(
                    if (state.paused) TablerIcons.PlayerPlay else TablerIcons.PlayerPause,
                    contentDescription = if (state.paused) stringResource(R.string.ui_resume) else stringResource(R.string.ui_pause),
                    tint = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            IconButton(onClick = onClose) {
                Icon(TablerIcons.X, contentDescription = stringResource(R.string.ui_close), tint = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
        Spacer(Modifier.height(8.dp))
        HorizontalDivider(color = dividerColor())
        Spacer(Modifier.height(8.dp))

        if (visibleLines.isEmpty()) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                Text(
                    stringResource(if (term.isEmpty()) R.string.no_items_to_display else R.string.ui_no_matching_logs),
                    style = MaterialTheme.typography.bodyLarge,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        } else {
            LazyColumn(state = if (searchOpen) searchListState else liveListState, modifier = Modifier.fillMaxSize()) {
                itemsIndexed(visibleLines) { index, line ->
                    Text(
                        line,
                        style = MaterialTheme.typography.bodySmall.copy(fontFamily = WinZMonoFontFamily),
                        color = MaterialTheme.colorScheme.onSurface,
                        modifier = Modifier
                            .fillMaxWidth()
                            .background(if (index % 2 != 0) MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.4f) else Color.Transparent)
                            .padding(vertical = 3.dp, horizontal = 4.dp)
                    )
                }
            }
        }
    }
}
