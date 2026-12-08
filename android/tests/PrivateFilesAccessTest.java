package org.s2arm.android;

import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;

/** Host coverage for PrivateFilesAccess (the same java.nio logic the device provider uses). */
public final class PrivateFilesAccessTest {
    public static void main(String[] args) throws Exception {
        Path files = Files.createTempDirectory("s2a-private-files");
        try {
            run(files);
        } finally {
            PrivateFilesAccess.deleteTree(files.toFile());
        }
        System.out.println("private files access: resolution, hidden keys/ and symlink escape passed");
    }

    private static void run(Path files) throws Exception {
        File dir = files.toFile();
        Path root = PrivateFilesAccess.root(dir);
        assert root != null && root.equals(files.toRealPath());

        // Malformed ids never resolve: no "..", no empty or "." segments, no absolute paths.
        assert PrivateFilesAccess.resolve(dir, "root") != null;
        assert PrivateFilesAccess.resolve(dir, "root/../keys") == null;
        assert PrivateFilesAccess.resolve(dir, "root/./games") == null;
        assert PrivateFilesAccess.resolve(dir, "root//games") == null;
        assert PrivateFilesAccess.resolve(dir, "/root/games") == null;
        assert PrivateFilesAccess.resolve(dir, "games") == null;
        assert PrivateFilesAccess.resolve(dir, "root/") == null;
        assert PrivateFilesAccess.resolve(dir, null) == null;

        // keys/ holds the player's prod.keys: hidden in the root listing and unreachable by id.
        Files.createDirectories(files.resolve("keys"));
        Files.write(files.resolve("keys/prod.keys"), new byte[] {1});
        Files.createDirectories(files.resolve("games"));
        assert PrivateFilesAccess.resolve(dir, "root/keys") == null;
        assert PrivateFilesAccess.resolve(dir, "root/keys/prod.keys") == null;
        List<File> top = PrivateFilesAccess.children(dir, root);
        assert top.size() == 1 && top.get(0).getName().equals("games") : top;

        // A symlink inside files/ must not hand out anything outside it.
        Path outside = Files.createTempDirectory("s2a-outside");
        try {
            Files.write(outside.resolve("secret.txt"), new byte[] {2});
            Files.createSymbolicLink(files.resolve("link"), outside);
            assert PrivateFilesAccess.resolve(dir, "root/link") == null;
            assert PrivateFilesAccess.resolve(dir, "root/link/secret.txt") == null;
        } finally {
            PrivateFilesAccess.deleteTree(outside.toFile());
        }

        // create / rename / delete round trip, duplicate names kept apart.
        File created = PrivateFilesAccess.create(dir, "root/games", false, "save.bin");
        assert created != null && created.isFile();
        File duplicate = PrivateFilesAccess.create(dir, "root/games", false, "save.bin");
        assert duplicate != null && duplicate.getName().equals("save (1).bin") : duplicate;
        File subdir = PrivateFilesAccess.create(dir, "root/games", true, "layout");
        assert subdir != null && subdir.isDirectory();
        assert PrivateFilesAccess.create(dir, "root", true, "keys") == null;
        assert PrivateFilesAccess.create(dir, "root/games", false, "a/b") == null;
        assert PrivateFilesAccess.create(dir, "root/missing", false, "x") == null;

        String id = PrivateFilesAccess.documentId(dir, created.toPath());
        assert "root/games/save.bin".equals(id) : id;
        File renamed = PrivateFilesAccess.rename(dir, id, "save2.bin");
        assert renamed != null && renamed.getName().equals("save2.bin");
        assert PrivateFilesAccess.rename(dir, "root/games/save2.bin", "save (1).bin") == null;
        assert PrivateFilesAccess.rename(dir, "root", "renamed") == null;
        assert PrivateFilesAccess.rename(dir, "root/games", "keys") == null;

        assert PrivateFilesAccess.isChild(dir, "root", "root/games/save2.bin");
        assert PrivateFilesAccess.isChild(dir, "root/games", "root/games/save2.bin");
        assert !PrivateFilesAccess.isChild(dir, "root", "root");
        assert !PrivateFilesAccess.isChild(dir, "root/games", "root/touch-layouts/x");
        assert !PrivateFilesAccess.isChild(dir, "root/keys", "root/keys/prod.keys");

        // MIME types the file manager shows.
        assert "text/plain".equals(PrivateFilesAccess.mimeType("red.log"));
        assert "application/zip".equals(PrivateFilesAccess.mimeType("game.s2arm"));
        assert "application/json".equals(PrivateFilesAccess.mimeType("touch.json"));
        assert "application/octet-stream".equals(PrivateFilesAccess.mimeType("readme"));

        assert PrivateFilesAccess.delete(dir, "root/games/save (1).bin");
        assert PrivateFilesAccess.delete(dir, "root/games");
        assert !Files.exists(files.resolve("games"));
        assert !PrivateFilesAccess.delete(dir, "root");
        assert !PrivateFilesAccess.delete(dir, "root/keys/prod.keys");
    }
}
