package io.github.elfhub

import android.app.AlertDialog
import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.content.res.ColorStateList
import android.net.Uri
import android.os.Bundle
import android.os.StatFs
import android.view.LayoutInflater
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.ListView
import android.widget.ProgressBar
import android.widget.TextView
import android.widget.Toast
import java.io.File
import java.io.IOException
import java.util.Locale
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger

/**
 * Lossless local translation patch / MOD manager styled after AliceHub's ModManagerActivity.
 * Supports Chinese patch overlays (`xermaoarchive.bin`, `AI6Win_CN.ini`, loose `.arc`/`.mes`/`.bin` overrides)
 * with automatic original-file backup into `.elfhub_backup/` and one-tap lossless restoration.
 */
class ModManagerActivity : ThemedActivity(), GameAccentHost {
    companion object {
        private const val REQ_PICK_PATCH = 4001
        private const val BACKUP_DIR_NAME = ".elfhub_backup"
        private const val ADDED_MANIFEST = ".added_files.txt"
        private const val STATE_RUNNING = 0
        private const val STATE_CANCELLED = 1
        private const val STATE_APPLYING = 2
        private const val PATCH_SPACE_MARGIN_BYTES = 48L * 1024L * 1024L
        private const val APPLY_SPACE_MARGIN_BYTES = 24L * 1024L * 1024L
        private val PAYLOAD_DIR_NAMES = setOf("data", "mes", "layer", "music", "voice", "effect", "cg", "bgm", "se", "script", "patch")
    }

    private enum class ApplyResult { APPLIED, WIN_ONLY }

    private data class BackupFileItem(
        val file: File,
        val relativePath: String,
        val sizeBytes: Long
    )

    private data class ModSnapshot(
        val gameRoot: File?,
        val backedUpFiles: List<BackupFileItem>,
        val addedCount: Int,
        val hasCnPatch: Boolean
    )

    private lateinit var gameId: String
    private lateinit var entry: ElfCatalogEntry
    private var gameRoot: File? = null
    private lateinit var listView: ListView
    private lateinit var titleView: TextView
    private lateinit var summaryView: TextView
    private lateinit var emptyView: TextView
    private var backedUpFiles: List<BackupFileItem> = emptyList()
    private var latestSnapshot: ModSnapshot? = null
    private lateinit var adapter: BackupAdapter
    private val ioExecutor = Executors.newSingleThreadExecutor { r ->
        Thread(r, "ModManagerIO").apply { isDaemon = true }
    }
    private val refreshGeneration = AtomicInteger(0)
    @Volatile
    private var activeCancelFlag: AtomicBoolean? = null
    private var activeProgressDialog: Dialog? = null

    override fun activeGameAccentColor(): Int =
        if (::entry.isInitialized) entry.accentColor else UiKit.primaryColor(this)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_mod_manager)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        gameId = intent.getStringExtra(GameHubActivity.EXTRA_GAME_ID)
            ?: GameCatalog.entries.firstOrNull()?.id.orEmpty()
        entry = ElfRuntimeUtils.entryFor(this, gameId)
        title = "${entry.localizedTitle(this)} · ${getString(R.string.mod_mgr_activity_title)}"

        listView = findViewById(R.id.mod_mgr_version_list)
        val header = LayoutInflater.from(this).inflate(R.layout.mod_manager_header, listView, false)
        listView.addHeaderView(header, null, false)

        val accent = entry.accentColor
        header.findViewById<View>(R.id.mod_mgr_header_card)?.background =
            UiKit.accentCard(this, accent, R.dimen.ui_radius_card, clickable = false)

        titleView = header.findViewById(R.id.mod_mgr_title)
        summaryView = header.findViewById(R.id.mod_mgr_summary)
        emptyView = header.findViewById(R.id.mod_mgr_empty_view)

        val btnInstall = header.findViewById<Button>(R.id.btn_mod_mgr_install)
        val btnDir = header.findViewById<Button>(R.id.btn_mod_mgr_switch_game)
        val btnRestore = header.findViewById<Button>(R.id.btn_mod_mgr_restore)

        btnInstall.background = UiKit.accentButtonBackground(this, accent, 14f)
        btnInstall.setTextColor(UiKit.contrastOn(accent))
        btnInstall.setOnClickListener { pickPatchArchive() }

        UiKit.styleTonalAccentButton(btnDir, accent)
        UiKit.styleWhiteDangerButton(btnRestore)
        btnDir.setOnClickListener {
            val path = gameRoot?.absolutePath ?: "-"
            AlertDialog.Builder(this)
                .setTitle(R.string.mod_mgr_game_dir)
                .setMessage(path)
                .setPositiveButton(R.string.ok, null)
                .setNeutralButton(GamepadBridge.tr(this, "复制路径", "パスをコピー", "Copy Path")) { _, _ ->
                    val cm = getSystemService(CLIPBOARD_SERVICE) as? ClipboardManager
                    cm?.setPrimaryClip(ClipData.newPlainText("Game Directory", path))
                    Toast.makeText(
                        this,
                        GamepadBridge.tr(this, "已复制路径", "パスをコピーしました", "Path copied"),
                        Toast.LENGTH_SHORT
                    ).show()
                }
                .show()
                .also { UiKit.tintAlertDialog(it, accent) }
        }
        btnRestore.setOnClickListener { confirmRestore() }

        adapter = BackupAdapter()
        listView.adapter = adapter
        refresh()
    }

    override fun onDestroy() {
        refreshGeneration.incrementAndGet()
        activeCancelFlag?.set(true)
        activeCancelFlag = null
        try { if (activeProgressDialog?.isShowing == true) activeProgressDialog?.dismiss() } catch (_: Throwable) {}
        activeProgressDialog = null
        ioExecutor.shutdownNow()
        super.onDestroy()
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }

    private fun isBackupMetadataFile(bdir: File, file: File): Boolean {
        if (file.parentFile != bdir) return false
        return file.name == ADDED_MANIFEST || file.name == "$ADDED_MANIFEST.tmp"
    }

    private fun listBackedUpFiles(bdir: File?): List<File> {
        if (bdir == null || !bdir.isDirectory) return emptyList()
        return bdir.walkTopDown()
            .filter { it.isFile && !isBackupMetadataFile(bdir, it) }
            .sortedBy { it.name }
            .toList()
    }

    private fun refresh() {
        titleView.text = entry.localizedTitle(this)
        val gen = refreshGeneration.incrementAndGet()
        val appCtx = applicationContext
        val currentRoot = gameRoot
        try {
            ioExecutor.execute {
                val snapshot = runCatching {
                    val root = currentRoot ?: GameList.findInstalledById(AppSettings.wrapThemeContext(appCtx), gameId)?.gameRoot
                    val bdir = root?.let { File(it, BACKUP_DIR_NAME) }
                    val rawBackups = listBackedUpFiles(bdir)
                    val items = rawBackups.map { f ->
                        val rel = if (bdir != null) f.relativeTo(bdir).path else f.name
                        BackupFileItem(f, rel, f.length())
                    }
                    val added = readAddedManifest(bdir)
                    val hasCn = root?.let { GameCatalog.hasChinesePatch(it) } == true
                    ModSnapshot(root, items, added.size, hasCn)
                }.getOrNull() ?: return@execute

                runOnUiThread {
                    if (isFinishing || isDestroyed || refreshGeneration.get() != gen) return@runOnUiThread
                    gameRoot = snapshot.gameRoot
                    latestSnapshot = snapshot
                    backedUpFiles = snapshot.backedUpFiles
                    val totalTouched = snapshot.backedUpFiles.size + snapshot.addedCount
                    summaryView.text = when {
                        snapshot.hasCnPatch && totalTouched > 0 ->
                            "${getString(R.string.mod_mgr_status_cn_installed)} · $totalTouched"
                        snapshot.hasCnPatch -> getString(R.string.mod_mgr_status_cn_installed)
                        totalTouched > 0 -> getString(R.string.mod_mgr_status_files, totalTouched)
                        else -> getString(R.string.mod_mgr_status_none)
                    }
                    if (snapshot.backedUpFiles.isEmpty()) {
                        val emptyText = if (snapshot.hasCnPatch) {
                            getString(R.string.mod_mgr_status_cn_installed)
                        } else {
                            getString(R.string.mod_mgr_empty)
                        }
                        UiKit.bindEmptyState(emptyView, R.drawable.ic_extension, emptyText)
                        emptyView.visibility = View.VISIBLE
                    } else {
                        emptyView.visibility = View.GONE
                    }
                    adapter.notifyDataSetChanged()
                }
            }
        } catch (_: RejectedExecutionException) {
        }
    }

    private fun isThisGameRunning(): Boolean =
        ElfRuntimeUtils.isGameProcessRunning(this) && AppSettings.getRunningGameId(this) == gameId

    private fun blockIfGameRunning(): Boolean {
        if (!isThisGameRunning()) return false
        val name = entry.localizedTitle(this)
        AlertDialog.Builder(this)
            .setTitle(R.string.mod_mgr_activity_title)
            .setMessage(
                GamepadBridge.tr(
                    this,
                    "《$name》正在后台运行，请先退出游戏后再安装或卸载补丁。",
                    "「$name」が実行中です。パッチのインストール・アンインストール前にゲームを終了してください。",
                    "\"$name\" is currently running. Please exit the game before installing or uninstalling patches."
                )
            )
            .setPositiveButton(R.string.ok, null)
            .show()
            .also { UiKit.tintAlertDialog(it, entry.accentColor) }
        return true
    }

    private fun ensureSpaceAvailable(dir: File, neededBytes: Long) {
        val target = if (dir.exists()) dir else (dir.parentFile ?: dir)
        val avail = StatFs(target.absolutePath).availableBytes
        if (avail < neededBytes) {
            throw IOException(getString(R.string.import_no_space))
        }
    }

    private fun pickPatchArchive() {
        if (activeCancelFlag != null || blockIfGameRunning()) return
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        try {
            @Suppress("DEPRECATION")
            startActivityForResult(intent, REQ_PICK_PATCH)
        } catch (_: ActivityNotFoundException) {
            Toast.makeText(this, R.string.picker_unavailable, Toast.LENGTH_SHORT).show()
        }
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        @Suppress("DEPRECATION")
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == REQ_PICK_PATCH && resultCode == RESULT_OK) {
            val uri = data?.data ?: return
            installPatchArchive(uri)
        }
    }

    private fun safeDismissActiveProgress(dlg: Dialog) {
        if (activeProgressDialog === dlg) activeProgressDialog = null
        try { if (dlg.isShowing) dlg.dismiss() } catch (_: Throwable) {}
    }

    private fun installPatchArchive(uri: Uri) {
        val root = gameRoot ?: return
        if (activeCancelFlag != null || blockIfGameRunning()) return
        val cancelled = AtomicBoolean(false)
        val opState = AtomicInteger(STATE_RUNNING)
        activeCancelFlag = cancelled

        val onColor = UiKit.accentOnSurface(this, entry.accentColor)
        val progress = Dialog(this).apply {
            setContentView(R.layout.progress_dialog)
            setTitle(R.string.mod_mgr_activity_title)
            setCancelable(false)
            setCanceledOnTouchOutside(false)
            findViewById<TextView>(R.id.text)?.text = getString(R.string.import_extracting)
            findViewById<ProgressBar>(R.id.progress_bar)?.apply {
                visibility = View.VISIBLE
                isIndeterminate = true
                indeterminateTintList = ColorStateList.valueOf(onColor)
                progressTintList = ColorStateList.valueOf(onColor)
            }
            findViewById<View>(R.id.btn_bg_install)?.visibility = View.GONE
            findViewById<View>(R.id.btn_pause_install)?.visibility = View.GONE
            findViewById<Button>(R.id.btn_cancel_install)?.apply {
                visibility = View.VISIBLE
                setOnClickListener {
                    if (opState.compareAndSet(STATE_RUNNING, STATE_CANCELLED)) {
                        cancelled.set(true)
                        isEnabled = false
                    }
                }
            }
        }
        val textView = progress.findViewById<TextView>(R.id.text)
        val cancelBtn = progress.findViewById<Button>(R.id.btn_cancel_install)
        activeProgressDialog = progress
        if (!isFinishing && !isDestroyed) progress.show()

        ioExecutor.execute {
            val cacheDir = AppStorage.cacheDir(this)
            val stage = File(cacheDir, "patch_${System.currentTimeMillis()}")
            try {
                val archiveSize = ArchiveExtractor.querySafSizeBytes(this, uri).coerceAtLeast(0L)
                val preflightNeeded = if (archiveSize > 0L) archiveSize * 2L + PATCH_SPACE_MARGIN_BYTES else PATCH_SPACE_MARGIN_BYTES
                ensureSpaceAvailable(cacheDir, preflightNeeded)
                ensureSpaceAvailable(root, preflightNeeded)

                val res = ArchiveExtractor.extractUriToDirectory(
                    context = this,
                    uri = uri,
                    destDir = stage,
                    isCancelled = { cancelled.get() }
                )
                if (res.passwordProtected) {
                    stage.deleteRecursively()
                    runOnUiThread {
                        safeDismissActiveProgress(progress)
                        if (!isFinishing && !isDestroyed) {
                            Toast.makeText(this, R.string.import_encrypted_hint, Toast.LENGTH_LONG).show()
                        }
                    }
                    return@execute
                }
                if (cancelled.get() || !opState.compareAndSet(STATE_RUNNING, STATE_APPLYING)) {
                    throw InstallCancelledException()
                }
                runOnUiThread {
                    if (!isFinishing && !isDestroyed && progress.isShowing) {
                        cancelBtn?.isEnabled = false
                        textView?.text = getString(R.string.mod_mgr_applying)
                    }
                }
                val applyResult = applyStagedPatchDir(stage, root)
                stage.deleteRecursively()
                runOnUiThread {
                    safeDismissActiveProgress(progress)
                    if (!isFinishing && !isDestroyed) {
                        when (applyResult) {
                            ApplyResult.WIN_ONLY -> {
                                AlertDialog.Builder(this)
                                    .setTitle(R.string.mod_mgr_activity_title)
                                    .setMessage(R.string.mod_mgr_win_only_error)
                                    .setPositiveButton(R.string.ok, null)
                                    .show()
                                    .also { UiKit.tintAlertDialog(it, entry.accentColor) }
                            }
                            ApplyResult.APPLIED -> {
                                refresh()
                                Toast.makeText(this, R.string.mod_mgr_applied_toast, Toast.LENGTH_SHORT).show()
                            }
                        }
                    }
                }
            } catch (_: InstallCancelledException) {
                stage.deleteRecursively()
                runOnUiThread {
                    safeDismissActiveProgress(progress)
                    if (!isFinishing && !isDestroyed) {
                        Toast.makeText(this, R.string.install_cancelled_toast, Toast.LENGTH_SHORT).show()
                    }
                }
            } catch (e: Exception) {
                stage.deleteRecursively()
                runOnUiThread {
                    safeDismissActiveProgress(progress)
                    if (!isFinishing && !isDestroyed) {
                        refresh()
                        Toast.makeText(this, getString(R.string.import_failed, e.message ?: "unknown"), Toast.LENGTH_LONG).show()
                    }
                }
            } finally {
                if (activeCancelFlag === cancelled) activeCancelFlag = null
            }
        }
    }

    private fun applyStagedPatchDir(stage: File, root: File): ApplyResult {
        val payloadRoot = unwrapPatchDir(stage)
        val patchFiles = payloadRoot.walkTopDown().filter { it.isFile }.toList()
        var hasUsableAsset = false
        var hasWinBin = false
        for (f in patchFiles) {
            val low = f.name.lowercase(Locale.ROOT)
            if (low.endsWith(".exe") || low.endsWith(".dll")) {
                hasWinBin = true
            } else if (!low.startsWith(".") && low != "thumbs.db" && low != "desktop.ini") {
                hasUsableAsset = true
            }
        }
        if (hasWinBin && !hasUsableAsset) {
            return ApplyResult.WIN_ONLY
        }

        val bdir = File(root, BACKUP_DIR_NAME)
        if (!bdir.isDirectory && !bdir.mkdirs()) {
            throw IOException("Cannot create backup directory")
        }
        val canonRoot = root.canonicalFile
        val canonPrefix = canonRoot.path + File.separator
        val rootResolver = ArchiveExtractor.CaseInsensitivePathResolver(canonRoot)
        val backupResolver = ArchiveExtractor.CaseInsensitivePathResolver(bdir)
        val addedSet = readAddedManifest(bdir).toMutableSet()
        val addedLowerSet = addedSet.map { it.lowercase(Locale.ROOT) }.toMutableSet()

        data class PlannedOp(val src: File, val dst: File, val variants: List<File>)
        val ops = mutableListOf<PlannedOp>()
        var totalCopyBytes = 0L

        for (src in patchFiles) {
            val low = src.name.lowercase(Locale.ROOT)
            if (low.endsWith(".exe") || low.endsWith(".dll") || low == ".ds_store" || low == "thumbs.db") continue
            val rawRel = ArchiveExtractor.sanitizeRelPath(src.relativeTo(payloadRoot).path) ?: continue
            val variants = rootResolver.findCaseVariants(rawRel)
            val resolvedDst = rootResolver.resolveFile(rawRel, createParentDirs = false) ?: continue
            val dst = resolvedDst.canonicalFile
            if (!dst.path.startsWith(canonPrefix)) continue
            val actualRel = dst.relativeTo(canonRoot).path.replace('\\', '/')
            val actualRelLow = actualRel.lowercase(Locale.ROOT)
            val exactBak = File(bdir, actualRel)
            if (!dst.exists() && !exactBak.exists() && actualRel !in addedSet &&
                (variants.isNotEmpty() || (backupResolver.findExistingFile(actualRel) == null && actualRelLow !in addedLowerSet))
            ) {
                addedSet.add(actualRel)
                addedLowerSet.add(actualRelLow)
            }
            totalCopyBytes += src.length()
            ops.add(PlannedOp(src, dst, variants))
        }

        ensureSpaceAvailable(root, totalCopyBytes + APPLY_SPACE_MARGIN_BYTES)

        if (addedSet.isNotEmpty()) {
            writeFileAtomically(File(bdir, ADDED_MANIFEST), addedSet.sorted().joinToString("\n") + "\n")
        }

        for (op in ops) {
            for (variant in op.variants) {
                if (!variant.isFile) continue
                val variantRel = variant.relativeTo(canonRoot).path.replace('\\', '/')
                val bak = File(bdir, variantRel)
                if (!bak.exists() && variantRel !in addedSet) {
                    bak.parentFile?.mkdirs()
                    variant.copyTo(bak, overwrite = false)
                }
                if (variant.canonicalFile != op.dst.canonicalFile) {
                    variant.delete()
                }
            }
            op.dst.parentFile?.mkdirs()
            val tmp = File(op.dst.parentFile, ".${op.dst.name}.patch.tmp")
            op.src.copyTo(tmp, overwrite = true)
            if (!tmp.renameTo(op.dst)) {
                tmp.copyTo(op.dst, overwrite = true)
                tmp.delete()
            }
        }
        return ApplyResult.APPLIED
    }

    private fun unwrapPatchDir(dir: File): File {
        var cur = dir
        for (depth in 0 until 4) {
            val entries = cur.listFiles()?.filterNot { it.name.startsWith(".") || it.name.equals("__MACOSX", true) } ?: break
            if (entries.size == 1 && entries[0].isDirectory && entries[0].name.lowercase(Locale.ROOT) !in PAYLOAD_DIR_NAMES) {
                cur = entries[0]
            } else {
                break
            }
        }
        return cur
    }

    private fun confirmRestore() {
        val root = gameRoot ?: return
        if (blockIfGameRunning()) return
        val snap = latestSnapshot
        val hasManaged = (snap?.backedUpFiles?.isNotEmpty() == true) || ((snap?.addedCount ?: 0) > 0)
        if (!hasManaged) {
            Toast.makeText(this, R.string.mod_mgr_no_backup_toast, Toast.LENGTH_SHORT).show()
            return
        }
        AlertDialog.Builder(this)
            .setTitle(R.string.action_uninstall_mod)
            .setMessage(R.string.mod_mgr_restore_confirm)
            .setPositiveButton(R.string.confirm) { _, _ -> performRestore(root) }
            .setNegativeButton(R.string.cancel, null)
            .show()
            .also { UiKit.tintAlertDialog(it, entry.accentColor) }
    }

    private fun performRestore(root: File) {
        val dlg = InstallManager.showIndefiniteDialog(
            this,
            getString(R.string.action_uninstall_mod),
            GamepadBridge.tr(this, "正在还原原版文件…", "元のファイルを復元中…", "Restoring original files..."),
            entry.accentColor
        )
        activeProgressDialog = dlg
        ioExecutor.execute {
            try {
                val bdir = File(root, BACKUP_DIR_NAME)
                val canonRoot = root.canonicalFile
                val canonPrefix = canonRoot.path + File.separator

                // 1. Delete files added by patch
                val added = readAddedManifest(bdir)
                for (rel in added) {
                    val f = File(canonRoot, rel).canonicalFile
                    if (f.path.startsWith(canonPrefix) && f.isFile) {
                        f.delete()
                    }
                }
                // 2. Restore backed up originals
                val backups = listBackedUpFiles(bdir)
                for (bak in backups) {
                    val rel = bak.relativeTo(bdir).path
                    val dst = File(canonRoot, rel).canonicalFile
                    if (!dst.path.startsWith(canonPrefix)) continue
                    dst.parentFile?.mkdirs()
                    if (dst.exists()) dst.delete()
                    if (!bak.renameTo(dst)) {
                        bak.copyTo(dst, overwrite = true)
                        bak.delete()
                    }
                }
                bdir.deleteRecursively()

                runOnUiThread {
                    safeDismissActiveProgress(dlg)
                    if (!isFinishing && !isDestroyed) {
                        refresh()
                        Toast.makeText(this, R.string.mod_mgr_restored_toast, Toast.LENGTH_SHORT).show()
                    }
                }
            } catch (e: Exception) {
                runOnUiThread {
                    safeDismissActiveProgress(dlg)
                    if (!isFinishing && !isDestroyed) {
                        refresh()
                        Toast.makeText(this, getString(R.string.import_failed, e.message ?: "unknown"), Toast.LENGTH_LONG).show()
                    }
                }
            }
        }
    }

    private fun readAddedManifest(bdir: File?): List<String> {
        if (bdir == null) return emptyList()
        val f = File(bdir, ADDED_MANIFEST)
        if (!f.isFile) return emptyList()
        return runCatching {
            f.readLines(Charsets.UTF_8).map { it.trim() }.filter { it.isNotEmpty() }
        }.getOrDefault(emptyList())
    }

    private fun writeFileAtomically(target: File, content: String) {
        target.parentFile?.mkdirs()
        val tmp = File(target.parentFile, "${target.name}.tmp")
        tmp.writeText(content, Charsets.UTF_8)
        if (!tmp.renameTo(target)) {
            target.writeText(content, Charsets.UTF_8)
            tmp.delete()
        }
    }

    private inner class BackupAdapter : BaseAdapter() {
        override fun getCount(): Int = backedUpFiles.size
        override fun getItem(position: Int): BackupFileItem = backedUpFiles[position]
        override fun getItemId(position: Int): Long = position.toLong()

        override fun getView(position: Int, convertView: View?, parent: ViewGroup): View {
            val view = convertView ?: LayoutInflater.from(this@ModManagerActivity)
                .inflate(R.layout.list_item_entry, parent, false)
            val item = getItem(position)
            view.findViewById<TextView>(R.id.title).text = item.relativePath
            view.findViewById<TextView>(R.id.meta).text = ElfRuntimeUtils.formatSize(item.sizeBytes)
            UiKit.bindChips(view, listOf(UiKit.Chip(getString(R.string.mod_mgr_tag_backup), UiKit.Tone.NEUTRAL)))
            return view
        }
    }
}
