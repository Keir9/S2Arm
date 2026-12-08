// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
package org.s2arm.android;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/**
 * Path logic behind PrivateFilesProvider: one documents root over Context.getFilesDir().
 *
 * <p>Document ids are "root" for files/ itself and "root/&lt;path&gt;" below it. The top-level
 * keys/ directory (the player's prod.keys, PlayerKeys) is never exposed: it is rejected on every
 * access and hidden from listings. Everything else in files/ is the player's own data (games,
 * touch layouts, imports) and is readable and writable through the system file manager.
 *
 * <p>Pure java.io / java.nio, so the host JVM test (tests/PrivateFilesAccessTest.java) runs the
 * same resolution code the device provider runs.
 */
final class PrivateFilesAccess {
    static final String ROOT_ID = "root";

    /** Top-level files/ entries never exposed: keys/ holds the player's prod.keys. */
    static final Set<String> HIDDEN_TOP_LEVEL = Collections.singleton("keys");

    private PrivateFilesAccess() {}

    /** Canonical root, or null when the directory cannot be resolved. */
    static Path root(File filesDir) {
        try {
            return filesDir.toPath().toRealPath();
        } catch (IOException e) {
            return null;
        }
    }

    /** The file behind a document id, or null when the id is malformed, hidden or escapes the root. */
    static Path resolve(File filesDir, String documentId) {
        Path root = root(filesDir);
        if (root == null || documentId == null) return null;
        if (documentId.equals(ROOT_ID)) return root;
        if (!documentId.startsWith(ROOT_ID + "/")) return null;
        String rest = documentId.substring(ROOT_ID.length() + 1);
        String[] segments = rest.split("/", -1);
        for (String segment : segments) {
            if (segment.isEmpty() || segment.equals(".") || segment.equals("..") || segment.indexOf('\0') >= 0)
                return null;
        }
        if (HIDDEN_TOP_LEVEL.contains(segments[0])) return null;
        Path candidate = root;
        for (String segment : segments) candidate = candidate.resolve(segment);
        // A symlink inside files/ must not hand out anything outside it: canonicalise the deepest
        // existing ancestor and require the canonical path to stay under the canonical root. The
        // not-yet-existing suffix (createDocument) was built from safe names only.
        Path existing = candidate;
        while (existing != null && !Files.exists(existing, LinkOption.NOFOLLOW_LINKS)) existing = existing.getParent();
        if (existing == null) return null;
        try {
            if (!existing.toRealPath().startsWith(root)) return null;
        } catch (IOException e) {
            return null;
        }
        return candidate;
    }

    /** Document id for a path inside files/, or null when it is not below the root. */
    static String documentId(File filesDir, Path path) {
        Path root = root(filesDir);
        if (root == null || path == null || !path.startsWith(root)) return null;
        String relative = root.relativize(path).toString().replace(File.separatorChar, '/');
        return relative.isEmpty() ? ROOT_ID : ROOT_ID + "/" + relative;
    }

    /** Children of a directory sorted by name; entries hidden from the root are filtered out. */
    static List<File> children(File filesDir, Path directory) {
        File[] listed = directory.toFile().listFiles();
        if (listed == null) return Collections.emptyList();
        Path root = root(filesDir);
        boolean isRoot = root != null && directory.equals(root);
        List<File> children = new ArrayList<>();
        for (File child : listed)
            if (!(isRoot && HIDDEN_TOP_LEVEL.contains(child.getName()))) children.add(child);
        children.sort((a, b) -> a.getName().compareTo(b.getName()));
        return children;
    }

    /** MIME type for a file; directories are reported by the provider as MIME_TYPE_DIR. */
    static String mimeType(String name) {
        String lower = name.toLowerCase(Locale.ROOT);
        int dot = lower.lastIndexOf('.');
        switch (dot >= 0 ? lower.substring(dot + 1) : "") {
            case "txt": case "log": case "md": return "text/plain";
            case "json": return "application/json";
            case "xml": return "text/xml";
            case "zip": case "s2arm": return "application/zip";
            case "apk": return "application/vnd.android.package-archive";
            default: return "application/octet-stream";
        }
    }

    /** New file or directory under the parent, or null when it cannot be created there. */
    static File create(File filesDir, String parentDocumentId, boolean directory, String displayName) {
        Path parent = resolve(filesDir, parentDocumentId);
        if (parent == null || !Files.isDirectory(parent)) return null;
        String name = sanitize(displayName);
        if (name == null) return null;
        Path root = root(filesDir);
        if (root != null && parent.equals(root) && HIDDEN_TOP_LEVEL.contains(name)) return null;
        File target = uniqueTarget(parent.toFile(), name);
        if (target == null) return null;
        try {
            return (directory ? target.mkdir() : target.createNewFile()) ? target : null;
        } catch (IOException e) {
            return null;
        }
    }

    /** Deletes the document and everything below it; false when the id is invalid or the delete fails. */
    static boolean delete(File filesDir, String documentId) {
        Path path = resolve(filesDir, documentId);
        Path root = root(filesDir);
        if (path == null || root == null || path.equals(root)) return false;
        return deleteTree(path.toFile());
    }

    /** Recursive delete; symbolic links are removed themselves, never followed out of the tree. */
    static boolean deleteTree(File file) {
        if (Files.isSymbolicLink(file.toPath())) return file.delete();
        File[] children = file.listFiles();
        if (children != null) for (File child : children) if (!deleteTree(child)) return false;
        return file.delete();
    }

    /** Renames a document in place; null when the id is invalid, the name hidden or the target exists. */
    static File rename(File filesDir, String documentId, String displayName) {
        Path path = resolve(filesDir, documentId);
        Path root = root(filesDir);
        if (path == null || root == null || path.equals(root) || path.getParent() == null) return null;
        String name = sanitize(displayName);
        if (name == null) return null;
        if (path.getParent().equals(root) && HIDDEN_TOP_LEVEL.contains(name)) return null;
        File target = new File(path.toFile().getParentFile(), name);
        return !target.exists() && path.toFile().renameTo(target) ? target : null;
    }

    /** True when the child document id lies strictly below the parent document id. */
    static boolean isChild(File filesDir, String parentDocumentId, String documentId) {
        Path parent = resolve(filesDir, parentDocumentId);
        Path child = resolve(filesDir, documentId);
        return parent != null && child != null && !child.equals(parent) && child.startsWith(parent);
    }

    /** A single plain name, or null when it could move the operation elsewhere. */
    private static String sanitize(String name) {
        if (name == null || name.isEmpty() || name.equals(".") || name.equals("..")) return null;
        if (name.indexOf('/') >= 0 || name.indexOf('\0') >= 0) return null;
        return name;
    }

    /** Name with a " (n)" suffix when it is taken, like the system file manager does. */
    private static File uniqueTarget(File directory, String name) {
        File target = new File(directory, name);
        if (!target.exists()) return target;
        int dot = name.lastIndexOf('.');
        String base = dot > 0 ? name.substring(0, dot) : name;
        String extension = dot > 0 ? name.substring(dot) : "";
        for (int i = 1; i < 1000; i++) {
            target = new File(directory, base + " (" + i + ")" + extension);
            if (!target.exists()) return target;
        }
        return null;
    }
}
