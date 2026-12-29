package org.overmindcore.client;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;

final class DataCopy {
    private static final String STAGE = ".incoming";
    private static final String SOURCE = "source.txt";
    private static final String INFO = ".build.info";
    private static final String[] PARTS = {INFO, DataFolder.DATA, "Maps"};
    private static final long SPARE = 256L << 20;
    private static final int BLOCK = 1 << 20;

    enum Kind { STOPPED, READ, WRITE, SPACE }

    static final class Failure extends IOException {
        final Kind kind;
        final String part;

        Failure(Kind kind, String part, Throwable cause) {
            super(kind + " " + part, cause);
            this.kind = kind;
            this.part = part;
        }
    }

    interface Progress {
        void at(long done, long all);
    }

    private static final class Item {
        final String name;
        final long size;
        final long time;

        Item(String name, long size, long time) {
            this.name = name;
            this.size = size;
            this.time = time;
        }
    }

    static final class Plan {
        final File from;
        final File own;
        final long bytes;
        final long done;
        final long free;
        private final List<Item> items;
        private final boolean same;

        private Plan(File from, File own, List<Item> items, long bytes, long done, long free, boolean same) {
            this.from = from;
            this.own = own;
            this.items = items;
            this.bytes = bytes;
            this.done = done;
            this.free = free;
            this.same = same;
        }

        long left() { return bytes - done; }

        long needed() { return left() + SPARE; }

        boolean fits() { return free >= needed(); }
    }

    static final class Meter {
        private static final long WINDOW = 6000;
        private final long[] times = new long[64];
        private final long[] bytes = new long[64];
        private int count;

        void add(long ms, long done) {
            int i = count % times.length;
            times[i] = ms;
            bytes[i] = done;
            ++count;
        }

        double speed() {
            if (count < 2) return 0;
            int last = count - 1, first = last;
            while (first > 0 && last - first < times.length - 1 && times[last % times.length] - times[first % times.length] < WINDOW) --first;
            long ms = times[last % times.length] - times[first % times.length];
            return ms < 1000 ? 0 : (bytes[last % bytes.length] - bytes[first % bytes.length]) * 1000.0 / ms;
        }

        long secondsLeft(long all) {
            double s = speed();
            return s <= 0 ? -1 : Math.round((all - bytes[(count - 1) % bytes.length]) / s);
        }
    }

    private DataCopy() {}

    static boolean possible(File from, File own) {
        if (from == null || own == null || new File(own, DataFolder.DATA).exists()) return false;
        try {
            return !from.getCanonicalFile().toPath().startsWith(own.getCanonicalFile().toPath());
        } catch (IOException e) {
            return false;
        }
    }

    static Plan plan(File from, File own) {
        List<Item> items = new ArrayList<>();
        for (String part : PARTS) list(from, part, items);
        long bytes = 0;
        for (Item i : items) bytes += i.size;
        File stage = new File(own, STAGE);
        boolean same = label(from, bytes).equals(read(new File(stage, SOURCE)));
        long done = 0;
        if (same) {
            for (Item i : items) if (have(new File(stage, i.name), i)) done += i.size;
        }
        long free = own.getUsableSpace() + (same ? partial(stage) : size(stage));
        return new Plan(from, own, items, bytes, done, free, same);
    }

    static void run(Plan p, Progress progress) throws Failure {
        if (!p.fits()) throw new Failure(Kind.SPACE, "", null);
        File stage = new File(p.own, STAGE);
        if (!p.same) discard(p.own);
        try {
            Files.createDirectories(stage.toPath());
            Files.write(new File(stage, SOURCE).toPath(), label(p.from, p.bytes).getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            throw new Failure(Kind.WRITE, STAGE, e);
        }
        long done = 0;
        List<Item> missing = new ArrayList<>();
        for (Item i : p.items) {
            if (have(new File(stage, i.name), i)) done += i.size;
            else missing.add(i);
        }
        progress.at(done, p.bytes);
        byte[] block = new byte[BLOCK];
        for (Item i : missing) {
            file(p.from, i, new File(stage, i.name), block, done, p.bytes, progress);
            done += i.size;
        }
        progress.at(p.bytes, p.bytes);
        String part = INFO;
        try {
            for (String name : new String[] {INFO, "Maps", DataFolder.DATA}) {
                part = name;
                File ready = new File(stage, name), to = new File(p.own, name);
                if (!ready.exists() || (to.isDirectory() && !name.equals(DataFolder.DATA))) continue;
                Files.move(ready.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING);
            }
        } catch (IOException e) {
            throw new Failure(Kind.WRITE, part, e);
        }
        discard(p.own);
    }

    static void discard(File own) {
        if (own != null) delete(new File(own, STAGE));
    }

    private static void file(File root, Item i, File to, byte[] block, long before, long all, Progress progress) throws Failure {
        File part = new File(to.getPath() + ".part");
        InputStream in;
        try {
            in = new FileInputStream(new File(root, i.name));
        } catch (IOException e) {
            throw new Failure(Kind.READ, i.name, e);
        }
        try (InputStream from = in) {
            Files.createDirectories(to.getParentFile().toPath());
            try (FileOutputStream out = new FileOutputStream(part)) {
                long at = 0;
                for (;;) {
                    if (Thread.currentThread().isInterrupted()) throw new Failure(Kind.STOPPED, i.name, null);
                    int n;
                    try {
                        n = from.read(block);
                    } catch (IOException e) {
                        throw new Failure(Kind.READ, i.name, e);
                    }
                    if (n < 0) break;
                    out.write(block, 0, n);
                    at += n;
                    progress.at(before + Math.min(at, i.size), all);
                }
                if (at != i.size) throw new Failure(Kind.READ, i.name, null);
                out.getFD().sync();
            }
            Files.move(part.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING);
            to.setLastModified(i.time);
        } catch (Failure e) {
            part.delete();
            throw e;
        } catch (IOException e) {
            part.delete();
            throw new Failure(Kind.WRITE, i.name, e);
        }
    }

    private static boolean have(File f, Item i) {
        return f.isFile() && f.length() == i.size && Math.abs(f.lastModified() - i.time) < 2000;
    }

    private static void list(File root, String name, List<Item> out) {
        File f = new File(root, name);
        if (Files.isSymbolicLink(f.toPath())) return;
        if (f.isFile()) {
            out.add(new Item(name, f.length(), f.lastModified()));
            return;
        }
        String[] all = f.list();
        if (all == null) return;
        java.util.Arrays.sort(all);
        for (String child : all) list(root, name + "/" + child, out);
    }

    private static String label(File from, long bytes) { return from.getPath() + "\n" + bytes + "\n"; }

    private static String read(File f) {
        try {
            return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8);
        } catch (IOException e) {
            return "";
        }
    }

    private static long partial(File f) {
        if (f.isFile()) return f.getName().endsWith(".part") ? f.length() : 0;
        long n = 0;
        File[] all = f.listFiles();
        if (all != null) for (File c : all) n += partial(c);
        return n;
    }

    private static long size(File f) {
        if (f.isFile()) return f.length();
        long n = 0;
        File[] all = f.listFiles();
        if (all != null) for (File c : all) n += size(c);
        return n;
    }

    private static void delete(File f) {
        if (!Files.isSymbolicLink(f.toPath())) {
            File[] all = f.listFiles();
            if (all != null) for (File c : all) delete(c);
        }
        f.delete();
    }
}
