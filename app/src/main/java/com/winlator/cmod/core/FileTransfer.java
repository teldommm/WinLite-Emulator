package com.winlator.cmod.core;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.function.BooleanSupplier;

public final class FileTransfer {
    private FileTransfer() {}
    public interface Progress { void update(long bytes, long total); }

    private static File resolve(File file) throws IOException {
        File parent = file.getAbsoluteFile().getParentFile();
        if (parent == null || Files.isSymbolicLink(file.toPath()))
            throw new IOException("Cannot transfer a root or symbolic link");
        return new File(parent.getCanonicalFile(), file.getName());
    }

    public static boolean paste(File from, File to, boolean move, boolean replace,
                                BooleanSupplier cancelled, Progress progress) throws IOException {
        File source = resolve(from), dest = resolve(to);
        if (source.toPath().startsWith(dest.toPath()) || dest.toPath().startsWith(source.toPath()) ||
                (dest.exists() && Files.isSameFile(source.toPath(), dest.toPath())))
            throw new IOException("Source and destination overlap");
        if (cancelled.getAsBoolean()) return false;
        if (move && !dest.exists() && source.renameTo(dest)) return true;

        File staging = Files.createTempDirectory(dest.getParentFile().toPath(), ".winlite-").toFile();
        File copy = new File(staging, "copy"), old = new File(staging, "previous");
        boolean committed = false;
        try {
            long total = NativeFileIndex.transferSize(source, cancelled);
            NativeFiles.copyTree(NativeFiles.path(source), NativeFiles.path(copy), null, 0, bytes -> {
                progress.update(bytes, total);
                return !cancelled.getAsBoolean();
            });
            if (NativeFileIndex.transferSize(copy, cancelled) != total ||
                    (move && NativeFileIndex.transferSize(source, cancelled) != total))
                throw new IOException("File sizes changed during transfer");
            if (cancelled.getAsBoolean()) return false;
            // Commit boundary. A late cancel must never delete the published copy.
            if (dest.exists() && (!replace || !dest.renameTo(old)))
                throw new IOException("Cannot replace destination");
            if (!copy.renameTo(dest)) {
                if (old.exists() && !old.renameTo(dest))
                    throw new IOException("Previous destination preserved at " + old);
                throw new IOException("Cannot publish copy");
            }
            committed = true;
            if (move) NativeFiles.remove(NativeFiles.path(source), false);
            return true;
        } catch (IOException failure) {
            if (committed) throw new IOException("Copy completed. Could not fully remove source.", failure);
            if (cancelled.getAsBoolean() && !old.exists()) return false;
            throw failure;
        } finally {
            // Keep the backup available if rollback failed.
            if (committed || !old.exists()) NativeFiles.remove(NativeFiles.path(staging), false);
        }
    }
}
