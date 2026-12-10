// SPDX-License-Identifier: GPL-2.0-or-later
package org.krita.android;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.attribute.FileTime;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/** Run with javac and java on the host. */
public final class PackagedAssetsTest {
    public static void main(String[] args) throws IOException {
        File root = Files.createTempDirectory("avelis-assets-test").toFile();
        File share = new File(root, "share");
        File base = new File(root, "base.apk");
        File split = new File(root, "split.apk");
        writePackage(base, "assets/etc/theme", "original", "assets/.hidden", "preserved",
                "AndroidManifest.xml", "ignore");
        writePackage(split, "assets/fonts/font.conf", "font");
        File[] packages = {base, split};

        check(PackagedAssets.install(share, "v1", packages).copied == 3, "fresh install");
        File theme = new File(share, "etc/theme");
        FileTime savedTime = FileTime.fromMillis(1000);
        Files.setLastModifiedTime(theme.toPath(), savedTime);
        check(PackagedAssets.install(share, "v1", new File[0]).alreadyInstalled, "returning start skips the APK");
        check(Files.getLastModifiedTime(theme.toPath()).equals(savedTime), "current files are untouched");

        File custom = new File(share, "user-extra");
        Files.writeString(custom.toPath(), "user artwork");
        writePackage(base, "assets/etc/theme", "modified", "assets/.hidden", "preserved",
                "assets/broken", "blocked");
        File blocker = new File(share, "broken");
        check(blocker.mkdir(), "injected directory at the destination of a file");
        try {
            PackagedAssets.install(share, "v2", packages);
            throw new AssertionError("expected copying to fail");
        } catch (IOException expected) {
            check(blocker.delete(), "remove the failure condition");
        }
        PackagedAssets.Result retry = PackagedAssets.install(share, "v2", packages);
        check(!retry.alreadyInstalled, "failed revision must remain pending");
        check(retry.copied + retry.reused == 4, "every packaged asset accounted for");
        check(Files.readString(theme.toPath()).equals("modified"), "update replaces same-sized changes");
        check(Files.readString(custom.toPath()).equals("user artwork"), "other files are preserved");
        check(Files.readString(new File(share, ".hidden").toPath()).equals("preserved"), "dotfiles are extracted");
        check(!new File(share, "AndroidManifest.xml").exists(), "other APK entries are ignored");
        check(PackagedAssets.install(share, "v2", packages).alreadyInstalled, "retry completes the revision");

        File unsafe = new File(root, "unsafe.apk");
        writePackage(unsafe, "assets/../escaped", "unsafe");
        try {
            PackagedAssets.install(share, "v3", new File[]{unsafe});
            throw new AssertionError("expected the invalid asset path to be rejected");
        } catch (IOException expected) {
            check(!new File(root, "escaped").exists(), "files are confined to share");
        }
        System.out.println("Packaged asset install, update, interruption, and path checks passed");
    }

    private static void writePackage(File file, String... entries) throws IOException {
        try (ZipOutputStream zip = new ZipOutputStream(new FileOutputStream(file))) {
            for (int i = 0; i < entries.length; i += 2) {
                zip.putNextEntry(new ZipEntry(entries[i]));
                zip.write(entries[i + 1].getBytes(StandardCharsets.UTF_8));
                zip.closeEntry();
            }
        }
    }

    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }
}
