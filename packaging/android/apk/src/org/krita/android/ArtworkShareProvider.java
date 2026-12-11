// SPDX-License-Identifier: GPL-2.0-or-later
package org.krita.android;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.Locale;

/** Resolves read grants for gallery artwork explicitly shared by the user. */
public final class ArtworkShareProvider extends ContentProvider {
    private static final String SUFFIX = ".artworks";

    static Uri shareUri(Context context, String path) throws IOException {
        File root = galleryRoot(context);
        File file = checkedArtwork(root, new File(path));
        String relative = file.getPath().substring(root.getPath().length() + 1);
        Uri.Builder uri = new Uri.Builder().scheme("content").authority(context.getPackageName() + SUFFIX);
        for (String segment : relative.split("/")) {
            uri.appendPath(segment);
        }
        return uri.build();
    }

    private static File galleryRoot(Context context) throws IOException {
        return new File(context.getFilesDir(), "Artworks").getCanonicalFile();
    }

    private static File checkedArtwork(File root, File file) throws IOException {
        File resolved = file.getCanonicalFile();
        if (!resolved.getPath().startsWith(root.getPath() + File.separator)
                || !resolved.getName().toLowerCase(Locale.ROOT).endsWith(".kra")
                || !resolved.isFile()) {
            throw new FileNotFoundException("Artwork is unavailable");
        }
        return resolved;
    }

    private File resolve(Uri uri) throws IOException {
        File root = galleryRoot(getContext());
        File file = root;
        for (String part : uri.getPathSegments()) {
            if (part.isEmpty() || part.equals(".") || part.equals("..") || part.indexOf('/') >= 0) {
                throw new FileNotFoundException("Invalid artwork path");
            }
            file = new File(file, part);
        }
        return checkedArtwork(root, file);
    }

    @Override public boolean onCreate() { return true; }

    @Override public String getType(Uri uri) { return "application/x-krita"; }

    @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) {
            throw new FileNotFoundException("Artwork shares are read-only");
        }
        try {
            return ParcelFileDescriptor.open(resolve(uri), ParcelFileDescriptor.MODE_READ_ONLY);
        } catch (IOException e) {
            throw new FileNotFoundException("Artwork is unavailable");
        }
    }

    @Override public Cursor query(Uri uri, String[] projection, String selection,
                                  String[] arguments, String sortOrder) {
        String[] columns = projection == null
                ? new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE} : projection;
        MatrixCursor cursor = new MatrixCursor(columns, 1);
        try {
            File file = resolve(uri);
            Object[] values = new Object[columns.length];
            for (int i = 0; i < columns.length; ++i) {
                if (OpenableColumns.DISPLAY_NAME.equals(columns[i])) values[i] = file.getName();
                if (OpenableColumns.SIZE.equals(columns[i])) values[i] = file.length();
            }
            cursor.addRow(values);
        } catch (IOException e) {
            // The requested artwork may have been moved since the chooser opened.
        }
        return cursor;
    }

    @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
    @Override public int update(Uri uri, ContentValues values, String selection, String[] arguments) {
        throw new UnsupportedOperationException();
    }
    @Override public int delete(Uri uri, String selection, String[] arguments) {
        throw new UnsupportedOperationException();
    }
}
