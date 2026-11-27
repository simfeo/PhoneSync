package com.idimus.phonesync

import android.Manifest
import android.content.ContentUris
import android.content.Context
import android.content.pm.PackageManager
import android.provider.MediaStore
import java.io.InputStream

data class MediaFile(val id: String, val name: String, val size: Long, val modified: Long, val path: String)

object MediaIndex {
    private const val TYPE_IMAGE = MediaStore.Files.FileColumns.MEDIA_TYPE_IMAGE
    private const val TYPE_VIDEO = MediaStore.Files.FileColumns.MEDIA_TYPE_VIDEO

    // paths are device folders such as "DCIM/Camera"; subfolders are included.
    fun list(context: Context, paths: List<String>): List<MediaFile> {
        val prefixes = paths.map { it.trim('/', '\\', ' ').replace('\\', '/') + "/" }.filter { it.length > 1 }
        if (prefixes.isEmpty()) return emptyList()

        val projection = arrayOf(
            MediaStore.Files.FileColumns._ID,
            MediaStore.Files.FileColumns.DISPLAY_NAME,
            MediaStore.Files.FileColumns.SIZE,
            MediaStore.Files.FileColumns.DATE_TAKEN,
            MediaStore.Files.FileColumns.DATE_MODIFIED,
            MediaStore.Files.FileColumns.RELATIVE_PATH,
            MediaStore.Files.FileColumns.MEDIA_TYPE,
        )
        val selection = "${MediaStore.Files.FileColumns.MEDIA_TYPE} IN ($TYPE_IMAGE, $TYPE_VIDEO) AND (" +
            prefixes.joinToString(" OR ") { "${MediaStore.Files.FileColumns.RELATIVE_PATH} LIKE ?" } + ")"
        val args = prefixes.map { "$it%" }.toTypedArray()

        val out = ArrayList<MediaFile>()
        context.contentResolver.query(
            MediaStore.Files.getContentUri(MediaStore.VOLUME_EXTERNAL), projection, selection, args, null
        )?.use { c ->
            while (c.moveToNext()) {
                val taken = c.getLong(3)
                val modified = if (taken > 0) taken else c.getLong(4) * 1000
                val prefix = if (c.getInt(6) == TYPE_VIDEO) "v" else "i"
                val name = c.getString(1) ?: continue
                out += MediaFile("$prefix${c.getLong(0)}", name, c.getLong(2), modified, c.getString(5) ?: "")
            }
        }
        return out
    }

    fun open(context: Context, id: String): Pair<InputStream, Long>? {
        val number = id.drop(1).toLongOrNull() ?: return null
        val collection = when (id.firstOrNull()) {
            'v' -> MediaStore.Video.Media.getContentUri(MediaStore.VOLUME_EXTERNAL)
            'i' -> MediaStore.Images.Media.getContentUri(MediaStore.VOLUME_EXTERNAL)
            else -> return null
        }
        var uri = ContentUris.withAppendedId(collection, number)
        if (context.checkSelfPermission(Manifest.permission.ACCESS_MEDIA_LOCATION) == PackageManager.PERMISSION_GRANTED) {
            uri = MediaStore.setRequireOriginal(uri)
        }
        val descriptor = context.contentResolver.openAssetFileDescriptor(uri, "r") ?: return null
        var length = descriptor.length
        if (length < 0) {
            context.contentResolver.query(uri, arrayOf(MediaStore.MediaColumns.SIZE), null, null, null)?.use { c ->
                if (c.moveToFirst()) length = c.getLong(0)
            }
        }
        return descriptor.createInputStream() to length
    }
}
