package io.github.elfhub

import android.content.Context
import java.io.File
import java.io.IOException
import java.util.Locale

data class InstalledGame(
    val entry: ElfCatalogEntry,
    val gameRoot: File?,
    val detectedEngine: ElfEngine?,
    val hasChinesePatch: Boolean
) {
    val isInstalled: Boolean get() = gameRoot != null && detectedEngine != null

    fun effectiveEngine(context: Context): ElfEngine {
        val override = AppSettings.getGameEngineOverride(context, entry.id)
        ElfEngine.fromId(override)?.let { return it }
        val root = gameRoot
        if (root != null && GameCatalog.findById(entry.id) != null && detectedEngine != entry.engine) {
            if (!GameCatalog.hasExplicitEngineFiles(root, detectedEngine)) {
                return entry.engine
            }
        }
        return detectedEngine ?: entry.engine
    }

    fun effectiveEncoding(context: Context): String {
        val pref = AppSettings.getGameEncodingOverride(context, entry.id)
        if (pref != AppSettings.ENCODING_AUTO) return pref
        return AppSettings.ENCODING_AUTO
    }
}

object GameList {
    class InstallFailureException(val messageRes: Int) : IOException("Install failure ($messageRes)")

    private val NON_ROOT_SUBDIRS = setOf(
        "save", "savedata", "directx", "redist", "__macosx",
        "movie", "bgm", "se", "voice", ".elfhub_backup", ".git"
    )

    fun findElfGameRoot(dir: File, maxDepth: Int = 3): Pair<File, ElfEngine>? {
        if (!dir.isDirectory) return null
        GameCatalog.detectEngine(dir)?.let { return dir to it }
        if (maxDepth <= 0) return null
        val children = dir.listFiles()
            ?.filter { child ->
                child.isDirectory &&
                    !child.name.startsWith(".") &&
                    child.name.lowercase(Locale.ROOT) !in NON_ROOT_SUBDIRS
            }
            ?.sortedBy { it.name }
            ?: return null
        for (child in children) {
            findElfGameRoot(child, maxDepth - 1)?.let { return it }
        }
        return null
    }

    fun scanAll(
        context: Context,
        sortMode: GameSortMode = AppSettings.getGameSortMode(context)
    ): List<InstalledGame> {
        val detectedById = mutableMapOf<String, Pair<File, ElfEngine>>()
        val customEntries = mutableListOf<InstalledGame>()
        val seenCustomIds = HashSet<String>()

        for (gamesDir in AppStorage.gameRoots(context)) {
            val folders = gamesDir.listFiles()
                ?.filter { it.isDirectory && !it.name.startsWith(".") }
                ?.sortedWith(compareByDescending<File> { ElfRuntimeUtils.isBuiltInGameId(it.name) }.thenBy { it.name })
                ?: continue
            for (folder in folders) {
                val found = findElfGameRoot(folder, maxDepth = 3) ?: continue
                val (root, detectedEngine) = found
                val catalogMatch = GameCatalog.findById(folder.name)
                    ?: GameCatalog.matchDirectory(root)
                    ?: GameCatalog.matchDirectory(folder)
                if (catalogMatch != null) {
                    detectedById.putIfAbsent(catalogMatch.id, root to detectedEngine)
                } else {
                    val customId = "custom_" + folder.name.lowercase(Locale.ROOT).replace(Regex("[^a-z0-9_]"), "_")
                    if (seenCustomIds.add(customId)) {
                        val customEntry = ElfCatalogEntry(
                            id = customId,
                            titleJa = folder.name,
                            titleZh = folder.name,
                            titleEn = folder.name,
                            year = 0,
                            engine = detectedEngine,
                            accentColor = if (detectedEngine == ElfEngine.AI6WIN) 0xFFD84374.toInt() else 0xFF00897B.toInt()
                        )
                        val hasCn = GameCatalog.hasChinesePatch(root)
                        customEntries += InstalledGame(customEntry, root, detectedEngine, hasCn)
                    }
                }
            }
        }

        val builtIn = GameCatalog.entries.map { entry ->
            val found = detectedById[entry.id]
            val root = found?.first
            val hasCn = root?.let { GameCatalog.hasChinesePatch(it) } ?: false
            InstalledGame(
                entry = entry,
                gameRoot = root,
                detectedEngine = found?.second,
                hasChinesePatch = hasCn
            )
        }

        val all = builtIn + customEntries
        return when (sortMode) {
            GameSortMode.NAME -> all.sortedWith(
                compareBy<InstalledGame> { it.entry.localizedTitle(context).lowercase(Locale.ROOT) }
            )
            GameSortMode.RELEASE_DATE -> all.sortedWith(
                compareByDescending<InstalledGame> { it.entry.year }
                    .thenBy { catalogIndex(it) }
            )
            GameSortMode.CATALOG -> all.sortedWith(
                compareByDescending<InstalledGame> { it.isInstalled }
                    .thenBy { catalogIndex(it) }
            )
        }
    }

    private fun catalogIndex(game: InstalledGame): Int {
        val idx = GameCatalog.entries.indexOfFirst { it.id == game.entry.id }
        return if (idx < 0) 999 else idx
    }

    fun findInstalledById(context: Context, id: String): InstalledGame? {
        if (id.isBlank()) return null
        val builtInEntry = GameCatalog.findById(id)
        if (builtInEntry != null) {
            for (gamesDir in AppStorage.gameRoots(context)) {
                val exactDir = File(gamesDir, id)
                if (exactDir.isDirectory) {
                    val found = findElfGameRoot(exactDir, maxDepth = 3)
                    if (found != null) {
                        val (root, eng) = found
                        return InstalledGame(builtInEntry, root, eng, GameCatalog.hasChinesePatch(root))
                    }
                }
                val others = gamesDir.listFiles()
                    ?.filter {
                        it.isDirectory &&
                            !it.name.startsWith(".") &&
                            it.name != id &&
                            !ElfRuntimeUtils.isBuiltInGameId(it.name)
                    }
                    ?.sortedBy { it.name }
                    ?: continue
                for (folder in others) {
                    val found = findElfGameRoot(folder, maxDepth = 3) ?: continue
                    val (root, eng) = found
                    val matched = GameCatalog.matchDirectory(root) ?: GameCatalog.matchDirectory(folder)
                    if (matched?.id == id) {
                        return InstalledGame(builtInEntry, root, eng, GameCatalog.hasChinesePatch(root))
                    }
                }
            }
            return InstalledGame(builtInEntry, null, null, false)
        }
        return scanAll(context, GameSortMode.CATALOG).firstOrNull { it.entry.id == id }
    }

    fun deleteGame(context: Context, game: InstalledGame): Boolean {
        val root = game.gameRoot ?: return false
        for (gamesDir in AppStorage.gameRoots(context)) {
            val canonGames = gamesDir.canonicalFile
            var target = root.canonicalFile
            while (target.parentFile != null && target.parentFile != canonGames) {
                target = target.parentFile!!
            }
            if (target.parentFile == canonGames) {
                return target.deleteRecursively()
            }
        }
        return root.deleteRecursively()
    }
}
