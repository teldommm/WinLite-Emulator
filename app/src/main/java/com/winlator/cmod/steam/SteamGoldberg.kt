package com.winlator.cmod.steam

import android.content.Context
import com.winlator.cmod.core.TarCompressorUtils
import java.io.File

/** Optional Goldberg regular mode. Never modifies an original without keeping a backup. */
object SteamGoldberg {
    init { System.loadLibrary("winlite_files") }
    private external fun findApis(root: ByteArray): ByteArray
    private external fun restoreApis(root: ByteArray, cleanup: Boolean)
    private external fun prepareApi(target: ByteArray, bundle: ByteArray, id: Int)

    private fun root(context: Context) = File(context.filesDir, "steam-components/goldberg")
    // Goldberg "regular" steam_api DLLs (x86 + x64) ship inside the APK: assets/winlitesteam/bionic/goldberg.tzst.
    private const val ASSET = "winlitesteam/bionic/goldberg.tzst"

    @JvmOverloads @Synchronized fun ensureInstalled(context: Context, progress: ((String, Long, Long) -> Unit)? = null) {
        if (File(root(context), "regular/x64/steam_api64.dll").isFile &&
            File(root(context), "regular/x86/steam_api.dll").isFile) return
        val archive = File(context.cacheDir, "goldberg-bundled.tzst")
        try {
            progress?.invoke("extract", 0L, 0L)
            context.assets.open(ASSET).use { input -> archive.outputStream().use { input.copyTo(it) } }
            root(context).mkdirs()
            check(TarCompressorUtils.extract(TarCompressorUtils.Type.ZSTD, archive, root(context), null)) {
                "Goldberg extraction failed."
            }
            check(File(root(context), "regular/x64/steam_api64.dll").isFile &&
                File(root(context), "regular/x86/steam_api.dll").isFile) {
                "Goldberg files are incomplete."
            }
        } catch (error: java.io.IOException) {
            throw IllegalStateException("Unable to unpack the bundled Goldberg component.", error)
        } finally {
            archive.delete()
        }
    }
    private val dllIndex = java.util.concurrent.ConcurrentHashMap<String, List<File>>()
    private fun invalidate(game: File) { dllIndex.remove(game.canonicalPath) }
    private fun apiDlls(game: File): List<File> {
        val root = game.canonicalFile
        return dllIndex.getOrPut(root.path) {
            findApis(root.path.toByteArray()).decodeToString().split('\u0000')
                .filter { it.isNotEmpty() }.map { File(it) }
        }
    }
    fun settingsDirectories(game: File) = apiDlls(game).map { File(it.parentFile, "steam_settings") }.distinct()
    @Synchronized fun restore(game: File) {
        invalidate(game)
        restoreApis(game.canonicalPath.toByteArray(), false)
    }

    @Synchronized fun clearBackups(game: File) {
        invalidate(game)
        restoreApis(game.canonicalPath.toByteArray(), true)
    }

    @Synchronized @JvmOverloads fun prepare(context: Context, game: File, id: Int, progress: ((String, Long, Long) -> Unit)? = null) {
        // Rescan: the game may have been downloaded or updated since the DLL index was last built.
        invalidate(game)
        val dlls = apiDlls(game).filter { it.isFile }
        if (dlls.isEmpty()) {
            // No Steamworks DLL means there is nothing for the emulator to replace: launch the executable
            // directly, without extracting Goldberg or touching any game file.
            android.util.Log.i("SteamOffline", "app=$id has no Steam API DLL; attempting direct offline launch")
            progress?.invoke("prepare", 0L, 0L)
            return
        }
        ensureInstalled(context, progress)
        progress?.invoke("prepare", 0L, 0L)
        val bundle = root(context).canonicalPath.toByteArray()
        dlls.forEach { prepareApi(it.path.toByteArray(), bundle, id) }
    }
}
