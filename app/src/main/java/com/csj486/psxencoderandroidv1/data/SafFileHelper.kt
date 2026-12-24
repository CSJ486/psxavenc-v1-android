package com.csj486.psxencoderandroidv1.data

import android.content.ContentResolver
import android.content.Context
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException

data class UriMeta(
    val displayName: String,
    val sizeBytes: Long
)

object SafFileHelper {

    const val CRASH_MARKER_NAME = ".encode_running.marker"
    private const val TEMP_DIR_NAME = "psx_encode_tmp"

    fun crashMarkerFile(context: Context): File =
        File(context.filesDir, CRASH_MARKER_NAME)

    fun writeCrashMarker(context: Context, description: String) {
        val marker = crashMarkerFile(context)
        marker.writeText(description)
    }

    fun clearCrashMarker(context: Context) {
        val marker = crashMarkerFile(context)
        if (marker.exists()) {
            marker.delete()
        }
    }

    fun consumeCrashMarker(context: Context): String? {
        val marker = crashMarkerFile(context)
        if (!marker.exists()) return null
        val text = runCatching { marker.readText() }.getOrNull()
        marker.delete()
        return text ?: "unknown job"
    }

    fun tempWorkDir(context: Context): File {
        val dir = File(context.cacheDir, TEMP_DIR_NAME)
        if (!dir.exists()) {
            dir.mkdirs()
        }
        return dir
    }

    fun cleanupOrphanTempFiles(context: Context) {
        val dir = File(context.cacheDir, TEMP_DIR_NAME)
        if (dir.exists()) {
            dir.listFiles()?.forEach { it.delete() }
        }
    }

    fun queryMeta(contentResolver: ContentResolver, uri: Uri): UriMeta {
        var name = uri.lastPathSegment ?: "input"
        var size = -1L
        if (uri.scheme == ContentResolver.SCHEME_FILE) {
            val path = uri.path
            if (!path.isNullOrBlank()) {
                val f = File(path)
                if (f.exists()) {
                    return UriMeta(f.name, f.length())
                }
            }
        }
        contentResolver.query(
            uri,
            arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE),
            null,
            null,
            null
        )?.use { cursor ->
            if (cursor.moveToFirst()) {
                val nameIdx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                val sizeIdx = cursor.getColumnIndex(OpenableColumns.SIZE)
                if (nameIdx >= 0 && !cursor.isNull(nameIdx)) {
                    name = cursor.getString(nameIdx)
                }
                if (sizeIdx >= 0 && !cursor.isNull(sizeIdx)) {
                    size = cursor.getLong(sizeIdx)
                }
            }
        }
        return UriMeta(name, size)
    }

    fun copyUriToTempFile(
        contentResolver: ContentResolver,
        uri: Uri,
        destFile: File,
        expectedSizeBytes: Long,
        isCancelled: () -> Boolean,
        onProgress: (bytesCopied: Long, totalBytes: Long) -> Unit
    ): Long {
        val buffer = ByteArray(256 * 1024)
        var total = 0L
        contentResolver.openInputStream(uri)?.use { input ->
            FileOutputStream(destFile).use { output ->
                while (true) {
                    if (isCancelled()) {
                        throw InterruptedException("Cancelled while copying input")
                    }
                    val read = input.read(buffer)
                    if (read < 0) break
                    if (read > 0) {
                        output.write(buffer, 0, read)
                        total += read
                        onProgress(total, expectedSizeBytes)
                    }
                }
                output.flush()
                output.fd.sync()
            }
        } ?: throw IOException("Could not open input stream for $uri")
        return total
    }

    /**
     * Stream-copy [sourceFile] into [destUri] via SAF and return exact written byte count.
     * Enforces P2 (caller must compare written bytes == sourceFile.length()).
     */
    fun copyTempFileToSaf(
        contentResolver: ContentResolver,
        sourceFile: File,
        destUri: Uri,
        isCancelled: () -> Boolean,
        onProgress: (bytesCopied: Long, totalBytes: Long) -> Unit
    ): Long {
        val expectedLength = sourceFile.length()
        val buffer = ByteArray(256 * 1024)
        var totalWritten = 0L

        val pfd: ParcelFileDescriptor = contentResolver.openFileDescriptor(destUri, "w")
            ?: throw IOException("Could not open destination URI for writing: $destUri")
        pfd.use { descriptor ->
            FileInputStream(sourceFile).use { input ->
                FileOutputStream(descriptor.fileDescriptor).use { output ->
                    while (true) {
                        if (isCancelled()) {
                            throw InterruptedException("Cancelled while copying output")
                        }
                        val read = input.read(buffer)
                        if (read < 0) break
                        if (read > 0) {
                            output.write(buffer, 0, read)
                            totalWritten += read
                            onProgress(totalWritten, expectedLength)
                        }
                    }
                    output.flush()
                    descriptor.fileDescriptor.sync()
                }
            }
        }
        return totalWritten
    }

    fun deleteSafDocumentBestEffort(contentResolver: ContentResolver, uri: Uri) {
        try {
            DocumentsContract.deleteDocument(contentResolver, uri)
        } catch (_: Exception) {
            // Provider may not support deletion; caller reports failure explicitly.
        }
    }

    fun createDocumentInTree(
        contentResolver: ContentResolver,
        treeUri: Uri,
        displayName: String
    ): Uri? {
        val parentId = DocumentsContract.getTreeDocumentId(treeUri)
        val parentDocUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, parentId)
        return DocumentsContract.createDocument(
            contentResolver,
            parentDocUri,
            "application/octet-stream",
            displayName
        )
    }

    fun queryFileInfo(context: Context, uri: Uri): UriMeta =
        queryMeta(context.contentResolver, uri)

    fun createOutputFile(
        context: Context,
        treeUri: Uri,
        mimeType: String,
        displayName: String
    ): Uri? {
        val parentId = DocumentsContract.getTreeDocumentId(treeUri)
        val parentDocUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, parentId)
        return DocumentsContract.createDocument(
            context.contentResolver,
            parentDocUri,
            mimeType,
            displayName
        )
    }
}
