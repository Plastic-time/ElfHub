package io.github.elfhub

import android.content.Context
import java.io.File
import java.io.IOException
import java.security.MessageDigest
import java.util.Locale

data class InstalledGame(
    val entry: ElfCatalogEntry,
    val gameRoot: File?,
    val detectedEngine: ElfEngine?,
    val hasChinesePatch: Boolean,
    val ai5GameId: String? = null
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
        "movie", "bgm", "se", "voice", ".elfhub_backup", ".git",
        "patch", "crack", "nodvd", "omake", "bonus", "extras", "manual"
    )

    private val GAME_ASSET_EXTENSIONS = setOf(
        "arc", "dat", "mes", "awd", "awf", "bin", "vsd", "gpx", "gp8", "gcc", "g24", "akb"
    )

    private data class RootCandidate(
        val root: File,
        val engine: ElfEngine,
        val hasGameAssets: Boolean,
        val assetBytes: Long,
        val assetCount: Int,
        val hasExplicit: Boolean
    )

    private fun parentIniReferencesSubdir(parent: File, subdirLower: String): Boolean {
        val inis = parent.listFiles()?.filter { f ->
            f.isFile && f.name.lowercase(Locale.ROOT).endsWith(".ini") && f.length() in 1L..65_536L
        }.orEmpty()
        val slash1 = "$subdirLower\\"
        val slash2 = "$subdirLower/"
        for (ini in inis) {
            val text = runCatching { ini.readBytes().toString(Charsets.ISO_8859_1).lowercase(Locale.ROOT) }
                .getOrDefault("")
            if (text.contains(slash1) || text.contains(slash2)) {
                return true
            }
        }
        return false
    }

    private fun isNestedAssetSubdirOf(parent: File, hasExplicitParent: Boolean, child: File): Boolean {
        if (!hasExplicitParent || !child.isDirectory) return false
        val childLower = child.name.lowercase(Locale.ROOT)
        if (childLower != "elfimage" && childLower != "data") return false
        val childFiles = child.listFiles()?.filter { it.isFile }.orEmpty()
        val hasAssets = childFiles.any { f ->
            f.name.lowercase(Locale.ROOT).substringAfterLast('.', "") in GAME_ASSET_EXTENSIONS
        }
        if (!hasAssets) return false
        if (childLower == "elfimage") {
            val parentHasIni = parent.listFiles()?.any { f ->
                val l = f.name.lowercase(Locale.ROOT)
                f.isFile && l.endsWith(".ini") && (l.startsWith("ai6win") || l.startsWith("ai5win") || l.startsWith("ai5eng"))
            } == true
            return parentHasIni || parentIniReferencesSubdir(parent, childLower)
        }
        return parentIniReferencesSubdir(parent, childLower)
    }

    private fun scoreRootCandidate(root: File, engine: ElfEngine): RootCandidate {
        val hasExplicit = GameCatalog.hasExplicitEngineFiles(root, engine)
        val children = root.listFiles().orEmpty()
        val files = children.filter { it.isFile }
        var assetBytes = 0L
        var assetCount = 0
        for (f in files) {
            val ext = f.name.lowercase(Locale.ROOT).substringAfterLast('.', "")
            if (ext in GAME_ASSET_EXTENSIONS) {
                assetCount++
                assetBytes += f.length().coerceAtLeast(0L)
            }
        }
        for (sub in children) {
            if (isNestedAssetSubdirOf(root, hasExplicit, sub)) {
                for (f in sub.listFiles()?.filter { it.isFile }.orEmpty()) {
                    val ext = f.name.lowercase(Locale.ROOT).substringAfterLast('.', "")
                    if (ext in GAME_ASSET_EXTENSIONS) {
                        assetCount++
                        assetBytes += f.length().coerceAtLeast(0L)
                    }
                }
            }
        }
        return RootCandidate(
            root = root,
            engine = engine,
            hasGameAssets = assetCount > 0,
            assetBytes = assetBytes,
            assetCount = assetCount,
            hasExplicit = hasExplicit
        )
    }

    private fun collectElfGameRoots(dir: File, maxDepth: Int, out: MutableList<RootCandidate>) {
        if (!dir.isDirectory) return
        val detected = GameCatalog.detectEngine(dir)
        var hasExplicit = false
        if (detected != null) {
            val cand = scoreRootCandidate(dir, detected)
            hasExplicit = cand.hasExplicit
            out += cand
        }
        if (maxDepth <= 0) return
        val children = dir.listFiles()
            ?.filter { child ->
                child.isDirectory &&
                    !child.name.startsWith(".") &&
                    child.name.lowercase(Locale.ROOT) !in NON_ROOT_SUBDIRS &&
                    !(detected != null && isNestedAssetSubdirOf(dir, hasExplicit, child))
            }
            ?.sortedBy { it.name }
            ?: return
        for (child in children) {
            collectElfGameRoots(child, maxDepth - 1, out)
        }
    }

    fun findElfGameRoot(dir: File, maxDepth: Int = 3): Pair<File, ElfEngine>? {
        if (!dir.isDirectory) return null
        val candidates = ArrayList<RootCandidate>()
        collectElfGameRoots(dir, maxDepth, candidates)
        val best = candidates.minWithOrNull(
            compareByDescending<RootCandidate> { it.hasGameAssets }
                .thenByDescending { it.assetBytes }
                .thenByDescending { it.hasExplicit }
                .thenByDescending { it.assetCount }
                .thenBy { it.root.path }
        ) ?: return null
        return best.root to best.engine
    }

    private val legacyMigrationLock = Any()
    private const val LEGACY_MIGRATION_JOURNAL = ".custom_id_migration_journal"

    private fun migrationJournalFile(context: Context): File =
        File(context.applicationContext.filesDir, LEGACY_MIGRATION_JOURNAL)

    private fun writeMigrationJournal(context: Context, legacyId: String, newId: String): Boolean {
        val target = migrationJournalFile(context)
        val dir = target.parentFile ?: return false
        dir.mkdirs()
        val tmp = File(dir, ".${target.name}.${System.nanoTime()}.tmp")
        return try {
            tmp.writeText("$legacyId\n$newId\n", Charsets.UTF_8)
            tmp.renameTo(target) || run {
                target.writeText("$legacyId\n$newId\n", Charsets.UTF_8)
                true
            }
        } catch (_: Throwable) {
            false
        } finally {
            if (tmp.exists()) runCatching { tmp.delete() }
        }
    }

    private fun deleteMigrationJournal(context: Context) {
        runCatching {
            val f = migrationJournalFile(context)
            if (f.exists()) f.delete()
        }
    }

    private fun rollbackSaveDirMove(oldDir: File, newDir: File): Boolean {
        if (!newDir.exists()) return true
        if (!oldDir.exists() && newDir.renameTo(oldDir)) return true
        return AppStorage.moveDirectorySafely(newDir, oldDir)
    }

    private fun rollbackPendingJournalIfNeeded(context: Context) {
        if (ElfRuntimeUtils.isGameProcessRunning(context) || AppStorage.isMigrationInProgress()) return
        val journal = migrationJournalFile(context)
        if (!journal.isFile) return
        val lines = runCatching { journal.readLines(Charsets.UTF_8) }.getOrNull() ?: return
        if (lines.size < 2) {
            deleteMigrationJournal(context)
            return
        }
        val legacyId = lines[0].trim()
        val newId = lines[1].trim()
        if (legacyId.isEmpty() || newId.isEmpty() || legacyId == newId) {
            deleteMigrationJournal(context)
            return
        }
        var allOk = true
        for (saveRoot in AppStorage.saveRoots(context)) {
            val oldDir = File(saveRoot, legacyId)
            val newDir = File(saveRoot, newId)
            if (newDir.isDirectory && hasAnyFileRecursively(newDir)) {
                if (!rollbackSaveDirMove(oldDir, newDir)) {
                    allOk = false
                }
            }
        }
        if (GamepadBridge.hasPerGameOverride(context, newId) && !GamepadBridge.hasPerGameOverride(context, legacyId)) {
            if (!GamepadBridge.migratePerGameProfile(context, newId, legacyId)) {
                allOk = false
            }
        }
        if (AppSettings.hasPerGamePrefs(context, newId)) {
            if (!AppSettings.migratePerGamePrefs(context, newId, legacyId)) {
                allOk = false
            }
        }
        if (allOk) {
            deleteMigrationJournal(context)
        }
    }

    private fun buildCustomGameId(folderName: String): String {
        val slug = folderName.lowercase(Locale.ROOT)
            .replace(Regex("[^a-z0-9]+"), "_")
            .trim('_')
            .take(24)
        val digest = MessageDigest.getInstance("SHA-256")
            .digest(folderName.toByteArray(Charsets.UTF_8))
        val hash8 = buildString(8) {
            for (i in 0 until 4) {
                append(String.format(Locale.ROOT, "%02x", digest[i]))
            }
        }
        return if (slug.isNotEmpty()) "custom_${slug}_$hash8" else "custom_$hash8"
    }

    private fun buildLegacyCustomGameId(folderName: String): String =
        "custom_" + folderName.lowercase(Locale.ROOT).replace(Regex("[^a-z0-9_]"), "_")

    private fun hasAnyFileRecursively(dir: File): Boolean {
        if (!dir.isDirectory) return false
        return dir.walkTopDown().any { it.isFile }
    }

    private fun hasSaveFilesForId(context: Context, gameId: String): Boolean {
        if (gameId.isBlank()) return false
        for (saveRoot in AppStorage.saveRoots(context)) {
            if (hasAnyFileRecursively(File(saveRoot, gameId))) return true
        }
        return false
    }

    private fun hasCustomArtifacts(context: Context, gameId: String): Boolean {
        if (gameId.isBlank()) return false
        return hasSaveFilesForId(context, gameId) ||
            AppSettings.hasPerGamePrefs(context, gameId) ||
            GamepadBridge.hasPerGameOverride(context, gameId)
    }

    private fun migrateLegacyCustomGameArtifacts(context: Context, legacyId: String, newId: String): Boolean {
        if (legacyId == newId) return true
        if (ElfRuntimeUtils.isGameProcessRunning(context) || AppStorage.isMigrationInProgress()) return false
        synchronized(legacyMigrationLock) {
            if (ElfRuntimeUtils.isGameProcessRunning(context) || AppStorage.isMigrationInProgress()) return false
            rollbackPendingJournalIfNeeded(context)
            if (migrationJournalFile(context).isFile) return false
            if (!hasCustomArtifacts(context, legacyId)) return true
            if (hasCustomArtifacts(context, newId)) return false

            // Pre-flight validate all save roots before moving anything so conflicts abort cleanly.
            val plannedSaveMoves = ArrayList<Pair<File, File>>()
            for (saveRoot in AppStorage.saveRoots(context)) {
                val oldDir = File(saveRoot, legacyId)
                if (!oldDir.isDirectory || !hasAnyFileRecursively(oldDir)) continue
                val newDir = File(saveRoot, newId)
                if (newDir.isDirectory && !hasAnyFileRecursively(newDir)) {
                    runCatching { newDir.deleteRecursively() }
                }
                if (newDir.exists()) return false
                plannedSaveMoves.add(oldDir to newDir)
            }

            if (!writeMigrationJournal(context, legacyId, newId)) {
                return false
            }

            val movedSaveDirs = ArrayList<Pair<File, File>>(plannedSaveMoves.size)
            var gamepadMoved = false
            var prefsMoved = false

            fun rollbackAll(): Boolean {
                var clean = true
                if (prefsMoved) {
                    if (!AppSettings.migratePerGamePrefs(context, newId, legacyId)) {
                        clean = false
                    }
                }
                if (gamepadMoved) {
                    if (!GamepadBridge.migratePerGameProfile(context, newId, legacyId)) {
                        clean = false
                    }
                }
                for ((oldDir, newDir) in movedSaveDirs.asReversed()) {
                    if (!rollbackSaveDirMove(oldDir, newDir)) {
                        clean = false
                    }
                }
                return clean
            }

            try {
                for ((oldDir, newDir) in plannedSaveMoves) {
                    val moved = oldDir.renameTo(newDir) || AppStorage.moveDirectorySafely(oldDir, newDir)
                    val oldStillHasFiles = oldDir.isDirectory && hasAnyFileRecursively(oldDir)
                    if (!moved || oldStillHasFiles) {
                        var rollbackClean = rollbackSaveDirMove(oldDir, newDir)
                        if (!rollbackAll()) rollbackClean = false
                        if (rollbackClean) deleteMigrationJournal(context)
                        return false
                    }
                    movedSaveDirs.add(oldDir to newDir)
                }

                val hadLegacyGamepad = GamepadBridge.hasPerGameOverride(context, legacyId)
                if (!GamepadBridge.migratePerGameProfile(context, legacyId, newId)) {
                    if (rollbackAll()) deleteMigrationJournal(context)
                    return false
                }
                gamepadMoved = hadLegacyGamepad

                if (!AppSettings.migratePerGamePrefs(context, legacyId, newId)) {
                    if (rollbackAll()) deleteMigrationJournal(context)
                    return false
                }
                prefsMoved = true

                // Clean up stale cached icon thumbnails keyed by legacyId (re-generated automatically).
                runCatching {
                    val iconPrefix = "${legacyId}_"
                    AppStorage.iconCacheDir(context).listFiles()?.forEach { f ->
                        if (f.isFile && f.name.startsWith(iconPrefix)) {
                            f.delete()
                        }
                    }
                }

                deleteMigrationJournal(context)
                return true
            } catch (_: Throwable) {
                if (rollbackAll()) deleteMigrationJournal(context)
                return false
            }
        }
    }

    private fun resolveAi5IdIfNeeded(
        context: Context,
        gameId: String,
        root: File?,
        detectedEngine: ElfEngine?,
        entryEngine: ElfEngine
    ): String? {
        if (root == null) return null
        val override = ElfEngine.fromId(AppSettings.getGameEngineOverride(context, gameId))
        val effective = override ?: detectedEngine ?: entryEngine
        return if (effective == ElfEngine.AI5WIN) GameCatalog.detectAi5GameId(root) else null
    }

    private data class ScannedCustomCandidate(
        val folderName: String,
        val root: File,
        val detectedEngine: ElfEngine,
        val newId: String,
        val legacyId: String
    )

    fun scanAll(
        context: Context,
        sortMode: GameSortMode = AppSettings.getGameSortMode(context)
    ): List<InstalledGame> {
        val detectedById = mutableMapOf<String, Pair<File, ElfEngine>>()
        val customCandidates = mutableListOf<ScannedCustomCandidate>()
        val seenNewCustomIds = HashSet<String>()

        for (gamesDir in AppStorage.gameRoots(context)) {
            val folders = gamesDir.listFiles()
                ?.filter { it.isDirectory && !it.name.startsWith(".") }
                ?.sortedWith(compareByDescending<File> { ElfRuntimeUtils.isBuiltInGameId(it.name) }.thenBy { it.name })
                ?: continue
            for (folder in folders) {
                val found = findElfGameRoot(folder, maxDepth = 3) ?: continue
                val (root, detectedEngine) = found
                val ancestorHints = collectAncestorFolderHints(folder, root)
                val catalogMatch = GameCatalog.findById(folder.name)
                    ?: GameCatalog.matchDirectory(root, ancestorHints)
                    ?: GameCatalog.matchDirectory(folder)
                if (catalogMatch != null) {
                    detectedById.putIfAbsent(catalogMatch.id, root to detectedEngine)
                } else {
                    val newId = buildCustomGameId(folder.name)
                    if (seenNewCustomIds.add(newId)) {
                        customCandidates += ScannedCustomCandidate(
                            folderName = folder.name,
                            root = root,
                            detectedEngine = detectedEngine,
                            newId = newId,
                            legacyId = buildLegacyCustomGameId(folder.name)
                        )
                    }
                }
            }
        }

        val legacyIdCounts = HashMap<String, Int>()
        for (cand in customCandidates) {
            legacyIdCounts[cand.legacyId] = (legacyIdCounts[cand.legacyId] ?: 0) + 1
        }

        val customEntries = mutableListOf<InstalledGame>()
        val seenEffectiveCustomIds = HashSet<String>()
        synchronized(legacyMigrationLock) {
            rollbackPendingJournalIfNeeded(context)
        }
        for (cand in customCandidates) {
            val effectiveId = if (
                cand.legacyId != cand.newId &&
                legacyIdCounts[cand.legacyId] == 1 &&
                hasCustomArtifacts(context, cand.legacyId) &&
                !hasCustomArtifacts(context, cand.newId)
            ) {
                if (migrateLegacyCustomGameArtifacts(context, cand.legacyId, cand.newId)) {
                    cand.newId
                } else {
                    cand.legacyId
                }
            } else {
                cand.newId
            }
            if (seenEffectiveCustomIds.add(effectiveId)) {
                val customEntry = ElfCatalogEntry(
                    id = effectiveId,
                    titleJa = cand.folderName,
                    titleZh = cand.folderName,
                    titleEn = cand.folderName,
                    year = 0,
                    engine = cand.detectedEngine,
                    accentColor = if (cand.detectedEngine == ElfEngine.AI6WIN) 0xFFD84374.toInt() else 0xFF00897B.toInt()
                )
                val hasCn = GameCatalog.hasChinesePatch(cand.root)
                val ai5Id = resolveAi5IdIfNeeded(context, effectiveId, cand.root, cand.detectedEngine, cand.detectedEngine)
                customEntries += InstalledGame(customEntry, cand.root, cand.detectedEngine, hasCn, ai5Id)
            }
        }

        val builtIn = GameCatalog.entries.map { entry ->
            val found = detectedById[entry.id]
            val root = found?.first
            val eng = found?.second
            val hasCn = root?.let { GameCatalog.hasChinesePatch(it) } ?: false
            val ai5Id = resolveAi5IdIfNeeded(context, entry.id, root, eng, entry.engine)
            InstalledGame(
                entry = entry,
                gameRoot = root,
                detectedEngine = eng,
                hasChinesePatch = hasCn,
                ai5GameId = ai5Id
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

    private fun collectAncestorFolderHints(outerFolder: File, resolvedRoot: File): List<String> {
        val hints = ArrayList<String>()
        var cur: File? = resolvedRoot.parentFile
        val outerPath = runCatching { outerFolder.canonicalPath }.getOrDefault(outerFolder.absolutePath)
        val rootName = resolvedRoot.name
        var steps = 0
        while (cur != null && steps < 6) {
            val node = cur
            val curPath = runCatching { node.canonicalPath }.getOrDefault(node.absolutePath)
            if (node.name.isNotBlank() && !node.name.equals(rootName, ignoreCase = true)) {
                hints += node.name
            }
            if (curPath == outerPath) break
            cur = node.parentFile
            steps++
        }
        if (outerFolder.name.isNotBlank() &&
            !outerFolder.name.equals(rootName, ignoreCase = true) &&
            hints.none { it.equals(outerFolder.name, ignoreCase = true) }
        ) {
            hints += outerFolder.name
        }
        return hints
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
                        val ai5Id = resolveAi5IdIfNeeded(context, id, root, eng, builtInEntry.engine)
                        return InstalledGame(builtInEntry, root, eng, GameCatalog.hasChinesePatch(root), ai5Id)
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
                    val ancestorHints = collectAncestorFolderHints(folder, root)
                    val matched = GameCatalog.matchDirectory(root, ancestorHints) ?: GameCatalog.matchDirectory(folder)
                    if (matched?.id == id) {
                        val ai5Id = resolveAi5IdIfNeeded(context, id, root, eng, builtInEntry.engine)
                        return InstalledGame(builtInEntry, root, eng, GameCatalog.hasChinesePatch(root), ai5Id)
                    }
                }
            }
            return InstalledGame(builtInEntry, null, null, false)
        }
        val scanned = scanAll(context, GameSortMode.CATALOG)
        scanned.firstOrNull { it.entry.id == id }?.let { return it }
        if (id.startsWith("custom_")) {
            val legacyMatches = scanned.filter { g ->
                g.entry.id.startsWith("custom_") && buildLegacyCustomGameId(g.entry.titleJa) == id
            }
            if (legacyMatches.size == 1) return legacyMatches[0]
        }
        return null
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
