package io.github.elfhub

import android.content.Context
import android.net.Uri
import android.os.StatFs
import android.provider.OpenableColumns
import android.util.Log
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.charset.Charset
import java.nio.charset.CodingErrorAction
import java.util.Locale

object ArchiveExtractor {
    private const val TAG = "ArchiveExtractor"
    private const val STAGE_SPACE_MARGIN_BYTES = 32L * 1024L * 1024L
    private const val STAGE_COPY_BUFFER_BYTES = 256 * 1024
    private const val STAGE_SPACE_CHECK_INTERVAL_BYTES = 16L * 1024L * 1024L
    private val GBK: Charset by lazy { Charset.forName("GBK") }
    private val SJIS: Charset by lazy { Charset.forName("Shift_JIS") }

    @Volatile
    private var loaded = false

    @Synchronized
    fun ensureLoaded() {
        if (loaded) return
        System.loadLibrary("archive_jni")
        loaded = true
    }

    interface NativeCallback {
        fun onEntry(rawPath: ByteArray, entrySize: Long): String?
        fun onProgress(totalBytesWritten: Long)
    }

    interface ZipFastCallback {
        fun decodeNonUtf8Names(rawNames: Array<ByteArray>): Array<String?>
        fun onZipProgress(doneBytes: Long, totalBytes: Long, doneFiles: Int, totalFiles: Int): Boolean
    }

    private const val ZIP_FAST_FALLBACK = -2

    @JvmStatic
    private external fun nativeIsFdSeekable(fd: Int): Boolean

    @JvmStatic
    private external fun nativeExtractFd(fd: Int, callback: NativeCallback): Int

    @JvmStatic
    private external fun nativeExtractZipParallel(
        fd: Int,
        destDir: String,
        threadCount: Int,
        callback: ZipFastCallback
    ): Int

    @JvmStatic
    private external fun nativeDeleteDirParallel(path: String, threadCount: Int): Boolean

    fun deleteDirectoryFast(dir: File): Boolean {
        if (!dir.exists()) return true
        val nativeOk = try {
            ensureLoaded()
            nativeDeleteDirParallel(dir.absolutePath, 0)
        } catch (_: Throwable) {
            false
        }
        if (nativeOk) return true
        return runCatching { dir.deleteRecursively() }.getOrDefault(false)
    }

    data class ExtractResult(
        val filesExtracted: Int,
        val bytesWritten: Long,
        val passwordProtected: Boolean = false
    )

    private fun countGbkPairs(raw: ByteArray): Pair<Int, Int> {
        var totalPairs = 0
        var extendedPairs = 0
        var i = 0
        val n = raw.size
        while (i < n) {
            val b = raw[i].toInt() and 0xFF
            if (b < 0x80) {
                i++
            } else if (b in 0x81..0xFE && i + 1 < n) {
                val b2 = raw[i + 1].toInt() and 0xFF
                if (b2 in 0x40..0xFE && b2 != 0x7F) {
                    totalPairs++
                    if (b <= 0xA0 || b2 <= 0xA0) {
                        extendedPairs++
                    }
                    i += 2
                } else {
                    i++
                }
            } else {
                i++
            }
        }
        return totalPairs to extendedPairs
    }

    private fun detectStrongCjkHint(raw: ByteArray): Boolean? {
        if (raw.all { (it.toInt() and 0xFF) < 0x80 }) return null
        val isUtf8 = try {
            Charsets.UTF_8.newDecoder()
                .onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT)
                .decode(ByteBuffer.wrap(raw))
            true
        } catch (_: Exception) {
            false
        }
        if (isUtf8) return null

        val gbk = String(raw, GBK)
        val sjis = String(raw, SJIS)
        val gbkReplacement = gbk.count { it == '\uFFFD' }
        val sjisReplacement = sjis.count { it == '\uFFFD' }
        if (sjisReplacement < gbkReplacement) return false
        if (gbkReplacement < sjisReplacement) return true
        if (sjisReplacement == 0) {
            val (totalGbkPairs, extGbkPairs) = countGbkPairs(raw)
            val sjisKana = sjis.count { it in '\u3040'..'\u30FF' }
            val gbkKana = gbk.count { it in '\u3040'..'\u30FF' }
            val sjisHalfKana = sjis.count { it in '\uFF61'..'\uFF9F' }
            if (sjisKana > gbkKana) return false
            if (sjisHalfKana > 0 && extGbkPairs > 0) return false
            if (totalGbkPairs > 0 && extGbkPairs == totalGbkPairs && sjisHalfKana == 0) return false
        }
        return null
    }

    fun decodeBestCjkText(raw: ByteArray, preferGbkOnTie: Boolean = true): String {
        return try {
            Charsets.UTF_8.newDecoder()
                .onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT)
                .decode(ByteBuffer.wrap(raw)).toString()
        } catch (_: Exception) {
            val gbk = String(raw, GBK)
            val sjis = String(raw, SJIS)
            val gbkReplacement = gbk.count { it == '\uFFFD' }
            val sjisReplacement = sjis.count { it == '\uFFFD' }
            if (sjisReplacement < gbkReplacement) return sjis
            if (gbkReplacement < sjisReplacement) return gbk
            if (sjisReplacement == 0) {
                val (totalGbkPairs, extGbkPairs) = countGbkPairs(raw)
                val sjisKana = sjis.count { it in '\u3040'..'\u30FF' }
                val gbkKana = gbk.count { it in '\u3040'..'\u30FF' }
                val sjisHalfKana = sjis.count { it in '\uFF61'..'\uFF9F' }
                if (sjisKana > gbkKana) return sjis
                if (sjisHalfKana > 0 && extGbkPairs > 0) return sjis
                if (totalGbkPairs > 0 && extGbkPairs == totalGbkPairs && sjisHalfKana == 0) return sjis
            }
            if (preferGbkOnTie) gbk else sjis
        }
    }

    fun decodePath(raw: ByteArray, preferGbkOnTie: Boolean = true): String =
        decodeBestCjkText(raw, preferGbkOnTie = preferGbkOnTie)

    fun sanitizeRelPath(path: String): String? {
        val norm = path.replace('\\', '/').trimStart('/')
        if (norm.isEmpty() || norm.endsWith("/")) return null
        val parts = norm.split('/').filter { it.isNotEmpty() && it != "." }
        if (parts.isEmpty() || parts.any { it == ".." }) return null
        return parts.joinToString("/")
    }

    internal fun saturatingAddBytes(a: Long, b: Long): Long {
        val ca = a.coerceAtLeast(0L)
        val cb = b.coerceAtLeast(0L)
        return if (ca > Long.MAX_VALUE - cb) Long.MAX_VALUE else ca + cb
    }

    internal fun saturatingMul2Bytes(a: Long): Long {
        val ca = a.coerceAtLeast(0L)
        return if (ca > Long.MAX_VALUE / 2L) Long.MAX_VALUE else ca * 2L
    }

    class CaseInsensitivePathResolver(rootDir: File) {
        private data class IndexedEntry(
            val file: File,
            val isDir: Boolean,
            var verifiedSafeDir: Boolean = false,
            var createdByUs: Boolean = false
        )
        private class DirBucket(
            val preferred: MutableMap<String, IndexedEntry> = HashMap(),
            val allByLower: MutableMap<String, MutableList<IndexedEntry>> = HashMap()
        )

        val canonRoot: File = rootDir.canonicalFile
        private val canonPrefix: String = canonRoot.path + File.separator
        private val dirIndex = HashMap<String, DirBucket>()

        private fun indexBucket(dir: File): DirBucket {
            val key = dir.path
            return dirIndex.getOrPut(key) {
                val bucket = DirBucket()
                if (dir.isDirectory) {
                    dir.listFiles()?.forEach { child ->
                        val low = child.name.lowercase(Locale.ROOT)
                        val childIsDir = child.isDirectory
                        val entry = IndexedEntry(child, childIsDir, verifiedSafeDir = false, createdByUs = false)
                        bucket.allByLower.getOrPut(low) { ArrayList(1) }.add(entry)
                        val prev = bucket.preferred[low]
                        val preferChild = when {
                            prev == null -> true
                            !prev.isDir && childIsDir -> true
                            prev.isDir && !childIsDir -> false
                            child.name == low && prev.file.name != low -> true
                            prev.file.name == low && child.name != low -> false
                            else -> child.name < prev.file.name
                        }
                        if (preferChild) {
                            bucket.preferred[low] = entry
                        }
                    }
                }
                bucket
            }
        }

        private fun indexDir(dir: File): MutableMap<String, IndexedEntry> = indexBucket(dir).preferred

        private fun resolveDirSegments(segments: List<String>, createDirs: Boolean): File? {
            var cur = canonRoot
            for (seg in segments) {
                val bucket = indexBucket(cur)
                val map = bucket.preferred
                val low = seg.lowercase(Locale.ROOT)
                val match = map[low]
                cur = when {
                    match != null && match.isDir -> {
                        if (!match.verifiedSafeDir) {
                            if (match.file.exists() && !match.file.isDirectory) return null
                            if (createDirs && !match.file.isDirectory && !match.file.mkdirs() && !match.file.isDirectory) {
                                return null
                            }
                            val canonChild = match.file.canonicalFile
                            if (canonChild != canonRoot && !canonChild.path.startsWith(canonPrefix)) return null
                            if (match.file.isDirectory) {
                                match.verifiedSafeDir = true
                            }
                        }
                        match.file
                    }
                    match != null -> return null
                    else -> {
                        val next = File(cur, seg)
                        if (createDirs) {
                            val created = next.mkdirs()
                            if (!created && !next.isDirectory) {
                                return null
                            }
                            if (!created) {
                                val canonNext = next.canonicalFile
                                if (canonNext != canonRoot && !canonNext.path.startsWith(canonPrefix)) {
                                    return null
                                }
                            }
                            val entry = IndexedEntry(next, isDir = true, verifiedSafeDir = true, createdByUs = true)
                            map[low] = entry
                            bucket.allByLower.getOrPut(low) { ArrayList(1) }.add(entry)
                            // Newly created directory is empty; pre-populate empty bucket to avoid FUSE listFiles()!
                            if (created) {
                                dirIndex[next.path] = DirBucket()
                            }
                        } else {
                            val entry = IndexedEntry(next, isDir = true, verifiedSafeDir = false, createdByUs = false)
                            map[low] = entry
                            bucket.allByLower.getOrPut(low) { ArrayList(1) }.add(entry)
                        }
                        next
                    }
                }
            }
            return cur
        }

        fun resolveDir(rawRelPath: String, createDirs: Boolean = true): File? {
            val norm = rawRelPath.replace('\\', '/').trim('/')
            if (norm.isEmpty()) return canonRoot
            val parts = norm.split('/').filter { it.isNotEmpty() && it != "." }
            if (parts.isEmpty() || parts.any { it == ".." }) return null
            return resolveDirSegments(parts, createDirs)
        }

        fun resolveFile(
            rawRelPath: String,
            createParentDirs: Boolean = true
        ): File? {
            val sanitized = sanitizeRelPath(rawRelPath) ?: return null
            val parts = sanitized.split('/')
            val parent = resolveDirSegments(parts.dropLast(1), createParentDirs) ?: return null
            val leaf = parts.last()
            if (leaf.isEmpty() || leaf == "." || leaf == ".." || '/' in leaf || '\\' in leaf || '\u0000' in leaf) {
                return null
            }
            val lowLeaf = leaf.lowercase(Locale.ROOT)
            val bucket = indexBucket(parent)
            val map = bucket.preferred
            val existing = map[lowLeaf]

            return when {
                existing != null && existing.isDir -> null
                existing != null -> {
                    if (!existing.createdByUs) {
                        if (existing.file.isDirectory) return null
                        val canonTarget = existing.file.canonicalFile
                        if (!canonTarget.path.startsWith(canonPrefix)) return null
                    }
                    existing.file
                }
                else -> {
                    val created = File(parent, leaf)
                    val entry = IndexedEntry(created, isDir = false, verifiedSafeDir = false, createdByUs = true)
                    map[lowLeaf] = entry
                    bucket.allByLower.getOrPut(lowLeaf) { ArrayList(1) }.add(entry)
                    created
                }
            }
        }

        fun findCaseVariants(rawRelPath: String): List<File> {
            val sanitized = sanitizeRelPath(rawRelPath) ?: return emptyList()
            val parts = sanitized.split('/')
            var currentDirs = listOf(canonRoot)
            for (seg in parts.dropLast(1)) {
                val segLower = seg.lowercase(Locale.ROOT)
                val nextDirs = ArrayList<File>()
                val seenDirPaths = HashSet<String>()
                for (dir in currentDirs) {
                    val entries = indexBucket(dir).allByLower[segLower] ?: continue
                    for (entry in entries) {
                        if (entry.isDir && entry.file.isDirectory) {
                            val canon = entry.file.canonicalFile
                            if (canon.path.startsWith(canonPrefix) && seenDirPaths.add(canon.path)) {
                                nextDirs.add(canon)
                            }
                        }
                    }
                }
                if (nextDirs.isEmpty()) return emptyList()
                currentDirs = nextDirs
            }
            val leaf = parts.last()
            val leafLower = leaf.lowercase(Locale.ROOT)
            val matches = ArrayList<File>()
            val seenFilePaths = HashSet<String>()
            for (dir in currentDirs) {
                val entries = indexBucket(dir).allByLower[leafLower] ?: continue
                for (entry in entries) {
                    if (!entry.isDir && entry.file.isFile) {
                        val canon = entry.file.canonicalFile
                        if (canon.path.startsWith(canonPrefix) && seenFilePaths.add(canon.path)) {
                            matches.add(canon)
                        }
                    }
                }
            }
            matches.sortWith(
                compareBy<File> {
                    val rel = it.relativeTo(canonRoot).path.replace('\\', '/')
                    if (rel == sanitized) 0 else if (it.name == leaf) 1 else 2
                }.thenBy { it.path }
            )
            return matches
        }

        fun findExistingFile(rawRelPath: String): File? {
            val sanitized = sanitizeRelPath(rawRelPath) ?: return null
            val parts = sanitized.split('/')
            var cur = canonRoot
            for (seg in parts.dropLast(1)) {
                val match = indexDir(cur)[seg.lowercase(Locale.ROOT)] ?: return null
                if (!match.isDir || !match.file.isDirectory) return null
                cur = match.file
            }
            val leaf = parts.last().lowercase(Locale.ROOT)
            val match = indexDir(cur)[leaf] ?: return null
            if (match.isDir || !match.file.isFile) return null
            val canonMatch = match.file.canonicalFile
            if (!canonMatch.path.startsWith(canonPrefix)) return null
            return match.file
        }
    }

    fun querySafDisplayName(context: Context, uri: Uri): String? {
        return runCatching {
            context.contentResolver.query(
                uri,
                arrayOf(OpenableColumns.DISPLAY_NAME),
                null,
                null,
                null
            )?.use { cursor ->
                val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (idx >= 0 && cursor.moveToFirst() && !cursor.isNull(idx)) {
                    cursor.getString(idx)
                } else null
            }
        }.getOrNull()
    }

    fun querySafSizeBytes(context: Context, uri: Uri): Long {
        return runCatching {
            context.contentResolver.query(
                uri,
                arrayOf(OpenableColumns.SIZE),
                null,
                null,
                null
            )?.use { cursor ->
                val sizeIdx = cursor.getColumnIndex(OpenableColumns.SIZE)
                if (sizeIdx >= 0 && cursor.moveToFirst() && !cursor.isNull(sizeIdx)) {
                    cursor.getLong(sizeIdx)
                } else {
                    -1L
                }
            } ?: -1L
        }.getOrDefault(-1L)
    }

    fun extractUriToDirectory(
        context: Context,
        uri: Uri,
        destDir: File,
        onProgress: ((Long, Int) -> Unit)? = null,
        isCancelled: () -> Boolean = { false },
        onDetailedProgress: ((doneBytes: Long, totalBytes: Long, doneFiles: Int, totalFiles: Int) -> Unit)? = null
    ): ExtractResult {
        ensureLoaded()
        if (isCancelled()) throw InstallCancelledException()
        destDir.mkdirs()
        val lctx = AppSettings.wrapThemeContext(context)

        var tempFile: File? = null
        val pfd = context.contentResolver.openFileDescriptor(uri, "r")
            ?: throw IOException("Cannot open selected archive")
        try {
            val fd = pfd.fd
            val safSize = querySafSizeBytes(context, uri).takeIf { it > 0L }
                ?: pfd.statSize.takeIf { it > 0L }
                ?: -1L
            val useFd: Int
            var stagedPfd: android.os.ParcelFileDescriptor? = null
            if (nativeIsFdSeekable(fd)) {
                val requiredDest = if (safSize > 0L) {
                    saturatingAddBytes(safSize.coerceAtMost(Long.MAX_VALUE / 2L), STAGE_SPACE_MARGIN_BYTES)
                } else {
                    STAGE_SPACE_MARGIN_BYTES
                }
                if (StatFs(destDir.absolutePath).availableBytes < requiredDest) {
                    throw IOException(lctx.getString(R.string.import_no_space))
                }
                useFd = fd
            } else {
                val cacheDir = AppStorage.cacheDir(context)
                val availBefore = StatFs(cacheDir.absolutePath).availableBytes
                val requiredBefore = if (safSize > 0L) {
                    saturatingAddBytes(safSize.coerceAtMost(Long.MAX_VALUE / 2L), STAGE_SPACE_MARGIN_BYTES)
                } else {
                    STAGE_SPACE_MARGIN_BYTES
                }
                if (availBefore < requiredBefore) {
                    throw IOException(lctx.getString(R.string.import_no_space))
                }
                val stagedFile = File(cacheDir, "import_${System.currentTimeMillis()}.bin")
                tempFile = stagedFile
                val buf = ByteArray(STAGE_COPY_BUFFER_BYTES)
                var stagedBytes = 0L
                var lastSpaceCheck = 0L
                FileInputStream(pfd.fileDescriptor).use { input ->
                    FileOutputStream(stagedFile).use { output ->
                        while (true) {
                            if (isCancelled()) throw InstallCancelledException()
                            val n = input.read(buf)
                            if (n < 0) break
                            output.write(buf, 0, n)
                            stagedBytes += n
                            if (stagedBytes - lastSpaceCheck >= STAGE_SPACE_CHECK_INTERVAL_BYTES) {
                                lastSpaceCheck = stagedBytes
                                if (StatFs(cacheDir.absolutePath).availableBytes < STAGE_SPACE_MARGIN_BYTES) {
                                    throw IOException(lctx.getString(R.string.import_no_space))
                                }
                            }
                        }
                    }
                }
                if (isCancelled()) throw InstallCancelledException()
                val requiredDest = saturatingAddBytes(stagedBytes, STAGE_SPACE_MARGIN_BYTES)
                if (StatFs(destDir.absolutePath).availableBytes < requiredDest) {
                    throw IOException(lctx.getString(R.string.import_no_space))
                }
                stagedPfd = android.os.ParcelFileDescriptor.open(stagedFile, android.os.ParcelFileDescriptor.MODE_READ_ONLY)
                useFd = stagedPfd.fd
            }
            try {
                if (isCancelled()) throw InstallCancelledException()
                return extractSeekableFd(lctx, useFd, destDir, onProgress, isCancelled, onDetailedProgress)
            } finally {
                stagedPfd?.close()
            }
        } finally {
            pfd.close()
            tempFile?.delete()
        }
    }

    fun extractFileToDirectory(
        archiveFile: File,
        destDir: File,
        onProgress: ((Long, Int) -> Unit)? = null,
        isCancelled: () -> Boolean = { false },
        onDetailedProgress: ((doneBytes: Long, totalBytes: Long, doneFiles: Int, totalFiles: Int) -> Unit)? = null,
        skipPreflightFullSize: Boolean = false
    ): ExtractResult {
        ensureLoaded()
        if (isCancelled()) throw InstallCancelledException()
        if (!archiveFile.isFile) throw IOException("Archive not found: ${archiveFile.name}")
        destDir.mkdirs()
        if (!skipPreflightFullSize) {
            val requiredDest = saturatingAddBytes(archiveFile.length().coerceAtLeast(0L), STAGE_SPACE_MARGIN_BYTES)
            if (StatFs(destDir.absolutePath).availableBytes < requiredDest) {
                throw IOException("Insufficient storage space")
            }
        }
        val pfd = android.os.ParcelFileDescriptor.open(
            archiveFile,
            android.os.ParcelFileDescriptor.MODE_READ_ONLY
        )
        return try {
            extractSeekableFd(
                lctx = null,
                fd = pfd.fd,
                destDir = destDir,
                onProgress = onProgress,
                isCancelled = isCancelled,
                onDetailedProgress = onDetailedProgress,
                skipPreflightFullSize = skipPreflightFullSize
            )
        } finally {
            pfd.close()
        }
    }

    private fun extractSeekableFd(
        lctx: Context?,
        fd: Int,
        destDir: File,
        onProgress: ((Long, Int) -> Unit)?,
        isCancelled: () -> Boolean,
        onDetailedProgress: ((doneBytes: Long, totalBytes: Long, doneFiles: Int, totalFiles: Int) -> Unit)?,
        skipPreflightFullSize: Boolean = false
    ): ExtractResult {
        val noSpaceMsg = lctx?.getString(R.string.import_no_space) ?: "Insufficient storage space"
        val canonDest = destDir.canonicalPath

        // Fast path: multi-threaded native Central-Directory ZIP extractor (zero per-entry JNI / FUSE realpath overhead).
        var fastWritten = 0L
        var fastPreflightChecked = false
        var fastLastSpaceCheck = 0L
        val fastStartMs = android.os.SystemClock.elapsedRealtime()
        val fastRc = try {
            nativeExtractZipParallel(fd, canonDest, 0, object : ZipFastCallback {
                override fun decodeNonUtf8Names(rawNames: Array<ByteArray>): Array<String?> {
                    if (isCancelled()) throw InstallCancelledException()
                    var stickyPreferGbk: Boolean? = null
                    for (raw in rawNames) {
                        when (detectStrongCjkHint(raw)) {
                            false -> stickyPreferGbk = false
                            true -> if (stickyPreferGbk == null) stickyPreferGbk = true
                            null -> Unit
                        }
                    }
                    val preferGbk = stickyPreferGbk ?: true
                    return Array(rawNames.size) { i ->
                        if ((i and 255) == 0 && isCancelled()) throw InstallCancelledException()
                        sanitizeRelPath(decodePath(rawNames[i], preferGbkOnTie = preferGbk))
                    }
                }

                override fun onZipProgress(
                    doneBytes: Long,
                    totalBytes: Long,
                    doneFiles: Int,
                    totalFiles: Int
                ): Boolean {
                    if (isCancelled()) throw InstallCancelledException()
                    fastWritten = doneBytes
                    if (!fastPreflightChecked) {
                        fastPreflightChecked = true
                        if (!skipPreflightFullSize && totalBytes > 0L) {
                            val needed = saturatingAddBytes(totalBytes, STAGE_SPACE_MARGIN_BYTES)
                            if (StatFs(canonDest).availableBytes < needed) {
                                throw IOException(noSpaceMsg)
                            }
                        } else if (skipPreflightFullSize) {
                            if (StatFs(canonDest).availableBytes < STAGE_SPACE_MARGIN_BYTES) {
                                throw IOException(noSpaceMsg)
                            }
                        }
                    } else if (doneBytes - fastLastSpaceCheck >= 64L * 1024L * 1024L) {
                        fastLastSpaceCheck = doneBytes
                        if (StatFs(canonDest).availableBytes < STAGE_SPACE_MARGIN_BYTES) {
                            throw IOException(noSpaceMsg)
                        }
                    }
                    onDetailedProgress?.invoke(doneBytes, totalBytes, doneFiles, totalFiles)
                    onProgress?.invoke(doneBytes, doneFiles)
                    return true
                }
            })
        } catch (e: UnsatisfiedLinkError) {
            Log.w(TAG, "nativeExtractZipParallel unavailable; falling back to libarchive", e)
            ZIP_FAST_FALLBACK
        }
        if (fastRc >= 0) {
            val elapsedMs = (android.os.SystemClock.elapsedRealtime() - fastStartMs).coerceAtLeast(1L)
            Log.i(TAG, "nativeExtractZipParallel files=$fastRc bytes=$fastWritten elapsed=${elapsedMs}ms")
            return ExtractResult(fastRc, fastWritten, passwordProtected = false)
        }
        if (fastRc != ZIP_FAST_FALLBACK) {
            throw IOException("Parallel ZIP extraction failed ($fastRc)")
        }

        // Fallback path: libarchive (RAR, 7z, TAR, encrypted ZIP, exotic ZIP codecs/symlinks).
        var count = 0
        var written = 0L
        var lastSpaceCheck = 0L
        var stickyPreferGbk: Boolean? = null
        val resolver = CaseInsensitivePathResolver(destDir)
        val rc = try {
            nativeExtractFd(fd, object : NativeCallback {
                override fun onEntry(rawPath: ByteArray, entrySize: Long): String? {
                    if (isCancelled()) throw InstallCancelledException()
                    when (detectStrongCjkHint(rawPath)) {
                        false -> stickyPreferGbk = false
                        true -> if (stickyPreferGbk == null) stickyPreferGbk = true
                        null -> Unit
                    }
                    val decoded = decodePath(rawPath, preferGbkOnTie = stickyPreferGbk ?: true)
                    val rel = sanitizeRelPath(decoded) ?: return null
                    val outFile = resolver.resolveFile(
                        rawRelPath = rel,
                        createParentDirs = true
                    ) ?: return null
                    count++
                    return outFile.absolutePath
                }

                override fun onProgress(totalBytesWritten: Long) {
                    if (isCancelled()) throw InstallCancelledException()
                    val delta = (totalBytesWritten - written).coerceAtLeast(0L)
                    written = totalBytesWritten
                    val isLargeSparseJump = delta > 4L * 1024L * 1024L
                    if (isLargeSparseJump || totalBytesWritten - lastSpaceCheck >= STAGE_SPACE_CHECK_INTERVAL_BYTES) {
                        lastSpaceCheck = totalBytesWritten
                        val avail = StatFs(destDir.absolutePath).availableBytes
                        val needed = if (isLargeSparseJump) {
                            saturatingAddBytes(delta, STAGE_SPACE_MARGIN_BYTES)
                        } else {
                            STAGE_SPACE_MARGIN_BYTES
                        }
                        if (avail < needed) {
                            throw IOException(noSpaceMsg)
                        }
                    }
                    onDetailedProgress?.invoke(totalBytesWritten, -1L, count, -1)
                    onProgress?.invoke(totalBytesWritten, count)
                }
            })
        } catch (e: IOException) {
            if (e.message?.startsWith("ENCRYPTED:") == true) {
                Log.i(TAG, "Archive is password-protected: ${e.message}")
                return ExtractResult(count, written, passwordProtected = true)
            }
            throw e
        }
        Log.i(TAG, "nativeExtractFd rc=$rc files=$count bytes=$written")
        if (rc < 0) {
            throw IOException("libarchive error code $rc")
        }
        return ExtractResult(count, written, passwordProtected = false)
    }
}
