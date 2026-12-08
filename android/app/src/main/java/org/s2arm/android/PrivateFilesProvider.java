// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
package org.s2arm.android;

import android.database.Cursor;
import android.database.MatrixCursor;
import android.os.CancellationSignal;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract.Document;
import android.provider.DocumentsContract.Root;
import android.provider.DocumentsProvider;
import java.io.File;
import java.io.FileNotFoundException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;

/**
 * Exposes the app's private files/ directory to the system file manager: a "S2Arm" entry in the
 * documents sidebar, so players can browse, copy out, add, rename and delete their own data
 * (games, touch layouts, imports) on the phone.
 *
 * <p>Guarded by android.permission.MANAGE_DOCUMENTS (signature-only, held by the system documents
 * UI), so third-party apps reach a file only when the player picks it in a picker. The keys/
 * directory (the player's prod.keys, PlayerKeys) is excluded in PrivateFilesAccess: never listed,
 * never resolvable. Everything else here is player-owned data.
 */
public final class PrivateFilesProvider extends DocumentsProvider {
    private static final String[] DEFAULT_ROOT_PROJECTION = {
        Root.COLUMN_ROOT_ID, Root.COLUMN_DOCUMENT_ID, Root.COLUMN_TITLE,
        Root.COLUMN_FLAGS, Root.COLUMN_ICON,
    };
    private static final String[] DEFAULT_DOCUMENT_PROJECTION = {
        Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE,
        Document.COLUMN_FLAGS, Document.COLUMN_SIZE, Document.COLUMN_LAST_MODIFIED,
    };
    private static final int DIRECTORY_FLAGS =
        Document.FLAG_DIR_SUPPORTS_CREATE | Document.FLAG_SUPPORTS_DELETE | Document.FLAG_SUPPORTS_RENAME;
    private static final int FILE_FLAGS =
        Document.FLAG_SUPPORTS_WRITE | Document.FLAG_SUPPORTS_DELETE | Document.FLAG_SUPPORTS_RENAME;

    @Override public boolean onCreate() { return true; }

    private File filesDir() { return getContext().getFilesDir(); }

    @Override public Cursor queryRoots(String[] projection) {
        MatrixCursor cursor = new MatrixCursor(projection != null ? projection : DEFAULT_ROOT_PROJECTION);
        String[] columns = cursor.getColumnNames();
        Object[] values = new Object[columns.length];
        for (int i = 0; i < columns.length; i++) {
            String column = columns[i];
            if (Root.COLUMN_ROOT_ID.equals(column)) values[i] = PrivateFilesAccess.ROOT_ID;
            else if (Root.COLUMN_DOCUMENT_ID.equals(column)) values[i] = PrivateFilesAccess.ROOT_ID;
            else if (Root.COLUMN_TITLE.equals(column))
                values[i] = getContext().getString(R.string.private_files_root_title);
            else if (Root.COLUMN_FLAGS.equals(column))
                values[i] = Root.FLAG_SUPPORTS_CREATE | Root.FLAG_SUPPORTS_IS_CHILD;
            else if (Root.COLUMN_ICON.equals(column)) values[i] = getContext().getApplicationInfo().icon;
        }
        cursor.addRow(values);
        return cursor;
    }

    @Override public Cursor queryDocument(String documentId, String[] projection) throws FileNotFoundException {
        Path path = PrivateFilesAccess.resolve(filesDir(), documentId);
        if (path == null) throw new FileNotFoundException(documentId);
        MatrixCursor cursor = new MatrixCursor(projection != null ? projection : DEFAULT_DOCUMENT_PROJECTION);
        addDocumentRow(cursor, documentId, path.toFile());
        return cursor;
    }

    @Override public Cursor queryChildDocuments(String parentDocumentId, String[] projection, String sortOrder)
            throws FileNotFoundException {
        Path directory = PrivateFilesAccess.resolve(filesDir(), parentDocumentId);
        if (directory == null || !Files.isDirectory(directory)) throw new FileNotFoundException(parentDocumentId);
        MatrixCursor cursor = new MatrixCursor(projection != null ? projection : DEFAULT_DOCUMENT_PROJECTION);
        List<File> children = PrivateFilesAccess.children(filesDir(), directory);
        for (File child : children) {
            String documentId = PrivateFilesAccess.documentId(filesDir(), child.toPath());
            if (documentId != null) addDocumentRow(cursor, documentId, child);
        }
        return cursor;
    }

    @Override public ParcelFileDescriptor openDocument(String documentId, String mode, CancellationSignal signal)
            throws FileNotFoundException {
        Path path = PrivateFilesAccess.resolve(filesDir(), documentId);
        if (path == null || !Files.isRegularFile(path)) throw new FileNotFoundException(documentId);
        return ParcelFileDescriptor.open(path.toFile(), ParcelFileDescriptor.parseMode(mode));
    }

    @Override public String createDocument(String parentDocumentId, String mimeType, String displayName)
            throws FileNotFoundException {
        boolean directory = Document.MIME_TYPE_DIR.equals(mimeType);
        File created = PrivateFilesAccess.create(filesDir(), parentDocumentId, directory, displayName);
        String documentId = created != null ? PrivateFilesAccess.documentId(filesDir(), created.toPath()) : null;
        if (documentId == null) throw new FileNotFoundException(displayName + " in " + parentDocumentId);
        return documentId;
    }

    @Override public void deleteDocument(String documentId) throws FileNotFoundException {
        if (!PrivateFilesAccess.delete(filesDir(), documentId)) throw new FileNotFoundException(documentId);
    }

    @Override public String renameDocument(String documentId, String displayName) throws FileNotFoundException {
        File renamed = PrivateFilesAccess.rename(filesDir(), documentId, displayName);
        String newDocumentId = renamed != null ? PrivateFilesAccess.documentId(filesDir(), renamed.toPath()) : null;
        if (newDocumentId == null) throw new FileNotFoundException(documentId);
        return newDocumentId;
    }

    @Override public boolean isChildDocument(String parentDocumentId, String documentId) {
        return PrivateFilesAccess.isChild(filesDir(), parentDocumentId, documentId);
    }

    private void addDocumentRow(MatrixCursor cursor, String documentId, File file) {
        boolean directory = file.isDirectory();
        String[] columns = cursor.getColumnNames();
        Object[] values = new Object[columns.length];
        for (int i = 0; i < columns.length; i++) {
            String column = columns[i];
            if (Document.COLUMN_DOCUMENT_ID.equals(column)) values[i] = documentId;
            else if (Document.COLUMN_DISPLAY_NAME.equals(column)) values[i] = file.getName();
            else if (Document.COLUMN_MIME_TYPE.equals(column))
                values[i] = directory ? Document.MIME_TYPE_DIR : PrivateFilesAccess.mimeType(file.getName());
            else if (Document.COLUMN_FLAGS.equals(column)) values[i] = directory ? DIRECTORY_FLAGS : FILE_FLAGS;
            else if (Document.COLUMN_SIZE.equals(column)) values[i] = directory ? null : file.length();
            else if (Document.COLUMN_LAST_MODIFIED.equals(column)) values[i] = file.lastModified();
        }
        cursor.addRow(values);
    }
}
