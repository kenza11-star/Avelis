// SPDX-License-Identifier: GPL-2.0-or-later
package org.krita.android;

import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Enumeration;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/** Installs the APK's read-only assets for libraries that require filesystem paths. */
final class PackagedAssets {
    private static final String PREFIX = "assets/";

    static final class Result {
        final boolean alreadyInstalled;
        final int copied;
        final int reused;

        Result(boolean alreadyInstalled, int copied, int reused) {
            this.alreadyInstalled = alreadyInstalled;
            this.copied = copied;
            this.reused = reused;
        }
    }

    private PackagedAssets() {}

    static synchronized Result install(File shareDirectory, String revision, File[] packages)
            throws IOException {
        File root = shareDirectory.getCanonicalFile();
        File revisionFile = new File(root.getParentFile(), ".avelis-assets-revision");
        if (root.isDirectory() && revision.equals(installedRevision(revisionFile))) {
            return new Result(true, 0, 0);
        }

        ensureDirectory(root);
        // One scratch file for the whole pass. A process restart may safely overwrite it.
        File staged = new File(root.getParentFile(), ".avelis-asset-staging");
        byte[] buffer = new byte[64 * 1024];
        int copied = 0;
        int reused = 0;
        for (File apk : packages) {
            try (ZipFile zip = new ZipFile(apk)) {
                Enumeration<? extends ZipEntry> entries = zip.entries();
                while (entries.hasMoreElements()) {
                    ZipEntry entry = entries.nextElement();
                    if (entry.isDirectory() || !entry.getName().startsWith(PREFIX)) {
                        continue;
                    }
                    String name = entry.getName().substring(PREFIX.length());
                    File destination = new File(root, name).getCanonicalFile();
                    if (!destination.getPath().startsWith(root.getPath() + File.separator)) {
                        throw new IOException("Invalid packaged asset path: " + name);
                    }
                    if (matches(destination, entry, buffer)) {
                        reused++;
                        continue;
                    }
                    ensureDirectory(destination.getParentFile());
                    try (InputStream in = zip.getInputStream(entry);
                         FileOutputStream out = new FileOutputStream(staged)) {
                        CRC32 checksum = new CRC32();
                        int count;
                        while ((count = in.read(buffer)) != -1) {
                            out.write(buffer, 0, count);
                            checksum.update(buffer, 0, count);
                        }
                        if (checksum.getValue() != entry.getCrc()) {
                            throw new IOException("Corrupt packaged asset: " + name);
                        }
                    }
                    replace(staged, destination);
                    copied++;
                }
            }
        }
        if (copied + reused == 0) {
            throw new IOException("No assets found in the installed APK");
        }

        try (FileOutputStream file = new FileOutputStream(staged);
             DataOutputStream out = new DataOutputStream(file)) {
            out.writeUTF(revision);
            out.flush();
            file.getFD().sync();
        }
        replace(staged, revisionFile);
        return new Result(false, copied, reused);
    }

    private static boolean matches(File file, ZipEntry entry, byte[] buffer) throws IOException {
        if (!file.isFile() || file.length() != entry.getSize()) {
            return false;
        }
        CRC32 checksum = new CRC32();
        try (FileInputStream in = new FileInputStream(file)) {
            int count;
            while ((count = in.read(buffer)) != -1) {
                checksum.update(buffer, 0, count);
            }
        }
        return checksum.getValue() == entry.getCrc();
    }

    private static String installedRevision(File file) {
        try (DataInputStream in = new DataInputStream(new FileInputStream(file))) {
            return in.readUTF();
        } catch (IOException e) {
            return "";
        }
    }

    private static void ensureDirectory(File directory) throws IOException {
        if (!directory.isDirectory() && !directory.mkdirs()) {
            throw new IOException("Cannot create asset directory: " + directory);
        }
    }

    private static void replace(File staged, File destination) throws IOException {
        if (!staged.renameTo(destination)) {
            throw new IOException("Cannot install asset: " + destination);
        }
    }
}
