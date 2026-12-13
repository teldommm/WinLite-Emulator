package com.winlator.cmod.steam

import com.winlator.cmod.container.NativeShortcut
import com.winlator.cmod.core.NativeLibraryIndex
import com.winlator.cmod.core.FileUtils
import android.content.Context
import androidx.compose.runtime.mutableIntStateOf
import com.winlator.cmod.container.ContainerManager
import com.winlator.cmod.container.Shortcut
import org.json.JSONObject
import java.io.File

object SteamGames {
    private val revision = mutableIntStateOf(0)
    val version get() = revision.intValue
    @JvmStatic fun displayName(shortcut: Shortcut): String = cleanTitle(shortcut.name, shortcut.getExtra("steamAppId"))
    fun cleanTitle(title: String, id: String): String = if (id.toIntOrNull() != null) title.removeSuffix(" [$id]") else title
    @JvmStatic fun launchTitle(context: Context, path: String?, title: String): String = runCatching {
        val lines = File(path ?: return title).readLines()
        val id = lines.firstOrNull { it.startsWith("steamAppId=") }?.substringAfter('=') ?: return title
        cleanTitle(title, id)
    }.getOrDefault(title)
    private data class CachedShortcut(val shortcut: Shortcut, val modified: Long, val length: Long, val containerModified: Long)
    private val shortcutCache = mutableMapOf<String, CachedShortcut>()
    @Synchronized fun changed() { shortcutCache.clear(); revision.intValue++ }
    fun info(context: Context, id: Int) = JSONObject(File(context.filesDir, "steam-library/$id.json").readText())
    fun directory(context: Context, id: Int): File = SteamStorage.directory(context, info(context, id))
    @Synchronized fun shortcut(context: Context, id: Int): Shortcut? {
        revision.intValue
        val key = "${context.filesDir.path}:$id"
        val preferred = context.getSharedPreferences("steam-settings", 0).getInt("steam-container-$id", -1)
        val cached = shortcutCache[key]
        if (cached != null && (preferred < 0 || cached.shortcut.container.id == preferred)) {
            val file = cached.shortcut.file
            if (file.isFile && file.lastModified() == cached.modified && file.length() == cached.length && cached.shortcut.container.configFile.lastModified() == cached.containerModified) return cached.shortcut
        }
        val containers = ContainerManager(context).containers.sortedBy { if (it.id == preferred) 0 else 1 }
        for (container in containers) {
            val match = NativeLibraryIndex.steamShortcut(container.desktopDir, id) ?: continue
            val shortcut = Shortcut(container, match)
            shortcutCache[key] = CachedShortcut(shortcut, match.lastModified(), match.length(), container.configFile.lastModified())
            return shortcut
        }
        shortcutCache.remove(key)
        return null
    }
    fun configured(context: Context, id: Int) = shortcut(context, id)?.getExtra("steamConfigured") == "1"
    fun draft(context: Context, id: Int, container: com.winlator.cmod.container.Container): Shortcut {
        container.desktopDir.mkdirs()
        val name = info(context, id).optJSONObject("common")?.optString("name").orEmpty()
            .replace(Regex("[^\\p{L}\\p{N} ._-]"), "_").take(100).ifBlank { "Steam" }
        val preferred = File(container.desktopDir, "$name.desktop")
        val file = if (!preferred.exists() || Shortcut(container, preferred).getExtra("steamAppId") == id.toString()) preferred else File(container.desktopDir, "$name [$id].desktop")
        if (file.exists()) return Shortcut(container, file)
        file.writeText(NativeShortcut.create("Steam-$id", null, "C:\\unconfigured.exe", null, null, -1, false))
        return Shortcut(container, file).apply {
            putExtra("steamAppId", id.toString())
            saveData()
        }
    }
    fun uninstall(context: Context, id: Int) {
        check(!SteamSession.gameActive && !SteamSession.downloading && SteamSession.installRequestId == 0) { "Close Steam games and pause downloads before uninstalling" }
        val shortcuts = ContainerManager(context).loadShortcuts().filter { it.getExtra("steamAppId") == id.toString() }
        val locked = mutableListOf<Int>()
        try {
            for (container in shortcuts.map { it.container }.distinctBy { it.id }) {
                check(com.winlator.cmod.core.ContainerSessionGate.edit(container.id)) { "Exit the container before uninstalling" }
                locked.add(container.id)
            }
            val dir = directory(context, id)
            val shared = SteamStorage.inUse(context, dir, id)
            check(!shared) { "Another installed Steam game shares this directory; uninstall the shared installation manually" }
            val root = SteamStorage.installationRoot(context, info(context, id)).toPath()
            check(dir.toPath().startsWith(root) && dir.toPath() != root) { "Invalid Steam installation directory" }
            if (dir.exists()) check(FileUtils.delete(dir)) { "Could not remove Steam installation" }
            check(FileUtils.delete(File(context.filesDir, "steam-library/$id.json"))) { "Could not remove Steam installation record" }
            context.getSharedPreferences("steam-settings", 0).edit().remove("pending-root-$id").apply()
            shortcuts.forEach { check(it.deleteFileAndPipelineCache()) { "Could not remove game shortcut" } }
        } finally { locked.forEach { com.winlator.cmod.core.ContainerSessionGate.edited(it) } }
    }
}
