package org.overmindcore.client;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.concurrent.CancellationException;

final class DataFolder {
    static final String DATA = "SC2Data";
    private static final String INFO = ".build.info";
    private static final int MAX_CHILDREN = 400;
    private static final int MAX_FILES = 60;

    enum State { COMPLETE, MISSING, UNREADABLE, DAMAGED }

    static final class Result {
        final State state;
        final File root;
        final String part;
        final String version;
        final long bytes;

        Result(State state, File root, String part, String version, long bytes) {
            this.state = state;
            this.root = root;
            this.part = part;
            this.version = version;
            this.bytes = bytes;
        }

        boolean complete() { return state == State.COMPLETE; }
    }

    private DataFolder() {}

    static File normalize(File chosen) {
        if (chosen == null) return null;
        if (new File(chosen, DATA).isDirectory()) return chosen;
        if (chosen.getName().equalsIgnoreCase(DATA) && new File(chosen, "data").isDirectory()) {
            return chosen.getParentFile() == null ? chosen : chosen.getParentFile();
        }
        File only = null;
        for (File child : folders(chosen)) {
            if (!new File(child, DATA).isDirectory()) continue;
            if (only != null) return chosen;
            only = child;
        }
        return only == null ? chosen : only;
    }

    interface Steps {
        void at(int done, int all);
    }

    static Result check(File root, boolean deep) { return check(root, deep, null); }

    static Result check(File root, boolean deep, Steps steps) {
        if (root == null) return new Result(State.MISSING, null, DATA, "", 0);
        if (!new File(root, DATA).isDirectory()) return missing(root, DATA);
        for (String sub : new String[] {"data", "indices", "config"}) {
            if (!new File(root, DATA + "/" + sub).isDirectory()) return missing(root, DATA + "/" + sub);
        }
        File info = new File(root, INFO);
        if (!info.isFile()) return missing(root, INFO);
        String version;
        try {
            version = version(new String(Files.readAllBytes(info.toPath()), StandardCharsets.UTF_8));
        } catch (IOException | RuntimeException e) {
            return new Result(State.UNREADABLE, root, INFO, "", 0);
        }
        File[] indices = new File(root, DATA + "/indices").listFiles();
        if (indices == null) return new Result(State.UNREADABLE, root, DATA + "/indices", version, 0);
        if (indices.length == 0) return missing(root, DATA + "/indices");

        File dir = new File(root, DATA + "/data");
        File[] files = dir.listFiles();
        if (files == null) return new Result(State.UNREADABLE, root, DATA + "/data", version, 0);
        TreeMap<Integer, Long> archives = new TreeMap<>();
        TreeMap<String, String> tables = new TreeMap<>();
        long bytes = 0;
        for (File f : files) {
            String n = f.getName();
            if (n.matches("data\\.\\d{3}")) {
                long size = f.length();
                archives.put(Integer.parseInt(n.substring(5)), size);
                bytes += size;
            } else if (n.matches("[0-9a-fA-F]{10}\\.idx")) {
                String bucket = n.substring(0, 2).toLowerCase();
                String old = tables.get(bucket);
                if (old == null || n.compareToIgnoreCase(old) > 0) tables.put(bucket, n);
            }
        }
        if (archives.isEmpty()) return missing(root, DATA + "/data/data.000");
        if (tables.isEmpty()) return missing(root, DATA + "/data/*.idx");
        for (int i = 0; i <= archives.lastKey(); ++i) {
            if (!archives.containsKey(i)) return missing(root, archive(i));
        }
        if (!deep) return new Result(State.COMPLETE, root, "", version, bytes);

        int done = 0;
        final int all = archives.size() + tables.size();
        for (Map.Entry<Integer, Long> a : archives.entrySet()) {
            step(steps, done++, all);
            if (!readable(new File(root, archive(a.getKey())), a.getValue())) {
                return new Result(State.UNREADABLE, root, archive(a.getKey()), version, bytes);
            }
        }
        TreeMap<Integer, Long> needed = new TreeMap<>();
        for (String name : tables.values()) {
            step(steps, done++, all);
            try {
                readTable(Files.readAllBytes(new File(dir, name).toPath()), needed);
            } catch (IOException e) {
                return new Result(State.UNREADABLE, root, DATA + "/data/" + name, version, bytes);
            } catch (RuntimeException e) {
                return new Result(State.DAMAGED, root, DATA + "/data/" + name, version, bytes);
            }
        }
        for (Map.Entry<Integer, Long> n : needed.entrySet()) {
            Long size = archives.get(n.getKey());
            if (size == null) return missing(root, archive(n.getKey()));
            if (size < n.getValue() && !lastOneCut(tables.values(), dir, archives, n.getKey())) return new Result(State.DAMAGED, root, archive(n.getKey()), version, bytes);
        }
        return new Result(State.COMPLETE, root, "", version, bytes);
    }

    static List<String> gaps(File root) {
        List<String> out = new ArrayList<>();
        if (!new File(root, INFO).isFile()) out.add(INFO);
        for (String sub : new String[] {"config", "indices", "data"}) {
            String name = DATA + "/" + sub;
            String[] inside = new File(root, name).list();
            if (inside == null || inside.length == 0) out.add(name);
        }
        File dir = new File(root, DATA + "/data");
        File[] files = dir.listFiles();
        if (files == null || files.length == 0) return out;
        TreeMap<Integer, Long> have = new TreeMap<>();
        TreeMap<String, String> tables = new TreeMap<>();
        for (File f : files) {
            String n = f.getName();
            if (n.matches("data\\.\\d{3}")) have.put(Integer.parseInt(n.substring(5)), f.length());
            else if (n.matches("[0-9a-fA-F]{10}\\.idx")) tables.merge(n.substring(0, 2).toLowerCase(), n, (a, b) -> a.compareToIgnoreCase(b) > 0 ? a : b);
        }
        TreeMap<Integer, Long> needed = new TreeMap<>();
        for (String name : tables.values()) {
            try {
                readTable(Files.readAllBytes(new File(dir, name).toPath()), needed);
            } catch (IOException | RuntimeException e) {
                out.add(DATA + "/data/" + name);
            }
        }
        if (tables.isEmpty()) out.add(DATA + "/data/*.idx");
        int last = Math.max(have.isEmpty() ? 0 : have.lastKey(), needed.isEmpty() ? 0 : needed.lastKey());
        for (int i = 0; i <= last; ++i) {
            Long size = have.get(i);
            if (size == null || size == 0) out.add(archive(i));
            else if (size < needed.getOrDefault(i, 0L) && !lastOneCut(tables.values(), dir, have, i)) out.add(archive(i));
        }
        return out;
    }

    private static void step(Steps steps, int done, int all) {
        if (Thread.currentThread().isInterrupted()) throw new CancellationException();
        if (steps != null) steps.at(done, all);
    }

    private static Result missing(File root, String part) { return new Result(State.MISSING, root, part, "", 0); }

    private static String archive(int i) { return String.format(java.util.Locale.ROOT, "%s/data/data.%03d", DATA, i); }

    private static boolean readable(File f, long size) {
        if (size <= 0) return false;
        try (RandomAccessFile r = new RandomAccessFile(f, "r")) {
            if (r.read() < 0) return false;
            r.seek(size - 1);
            return r.read() >= 0;
        } catch (IOException e) {
            return false;
        }
    }

    private static boolean lastOneCut(Iterable<String> tables, File dir, TreeMap<Integer, Long> archives, int archive) {
        if (archive != archives.lastKey()) return false;
        final long size = archives.get(archive);
        final int[] cut = {0};
        final long[] start = {0};
        try {
            for (String name : tables)
                eachEntry(Files.readAllBytes(new File(dir, name).toPath()), (at, from, length) -> {
                    if (at != archive || from + length <= size) return;
                    ++cut[0];
                    start[0] = from;
                });
        } catch (IOException | RuntimeException e) {
            return false;
        }
        return cut[0] == 1 && start[0] < size;
    }

    interface Entry {
        void at(int archive, long from, long length);
    }

    static void readTable(byte[] raw, Map<Integer, Long> needed) {
        eachEntry(raw, (archive, from, length) -> needed.merge(archive, from + length, Math::max));
    }

    private static void eachEntry(byte[] raw, Entry entries) {
        ByteBuffer b = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN);
        int at = (8 + b.getInt(0) + 15) & ~15;
        int sizeBytes = b.get(12) & 0xff, offsetBytes = b.get(13) & 0xff, keyBytes = b.get(14) & 0xff, bits = b.get(15) & 0xff;
        int entry = keyBytes + offsetBytes + sizeBytes;
        if (sizeBytes != 4 || offsetBytes != 5 || keyBytes == 0 || bits == 0 || bits > 39) throw new IllegalArgumentException("table header");
        int length = b.getInt(at);
        at += 8;
        if (length < 0 || at + (long) length > raw.length) throw new IllegalArgumentException("table length");
        for (int end = at + length; at + entry <= end; at += entry) {
            long packed = 0;
            for (int i = 0; i < offsetBytes; ++i) packed = packed << 8 | (raw[at + keyBytes + i] & 0xff);
            long size = b.getInt(at + keyBytes + offsetBytes) & 0xffffffffL;
            if (size == 0) continue;
            entries.at((int) (packed >>> bits), packed & ((1L << bits) - 1), size);
        }
    }

    static String version(String text) {
        String[] lines = text.split("\r?\n");
        String[] head = lines[0].split("\\|", -1);
        int version = -1, active = -1;
        for (int i = 0; i < head.length; ++i) {
            if (head[i].startsWith("Version!")) version = i;
            if (head[i].startsWith("Active!")) active = i;
        }
        String first = "";
        for (int l = 1; l < lines.length; ++l) {
            String[] row = lines[l].split("\\|", -1);
            if (version < 0 || version >= row.length) continue;
            if (first.isEmpty()) first = row[version];
            if (active >= 0 && active < row.length && row[active].equals("1")) return row[version];
        }
        return first;
    }

    static List<File> places(File own, List<File> volumes) {
        Set<File> out = new LinkedHashSet<>();
        if (own != null) {
            out.add(own);
            out.addAll(folders(own));
        }
        for (File v : volumes) {
            out.add(v);
            for (String sub : new String[] {"Download", "Documents"}) {
                File d = new File(v, sub);
                out.add(d);
                for (File child : folders(d)) {
                    out.add(child);
                    out.addAll(folders(child));
                }
            }
            for (File child : folders(v)) {
                if (child.getName().equals("Android") || child.getName().equals("Download") || child.getName().equals("Documents")) continue;
                out.add(child);
                out.addAll(folders(child));
            }
        }
        return new ArrayList<>(out);
    }

    static List<File> search(File own, List<File> volumes) {
        List<File> found = new ArrayList<>();
        for (File f : places(own, volumes)) {
            if (new File(f, DATA).isDirectory()) found.add(f);
        }
        return found;
    }

    static List<File> folders(File dir) {
        List<File> out = new ArrayList<>();
        File[] all = dir.listFiles();
        if (all == null) return out;
        Arrays.sort(all);
        for (File f : all) {
            if (f.getName().startsWith(".") || !f.isDirectory()) continue;
            out.add(f);
            if (out.size() >= MAX_CHILDREN) break;
        }
        return out;
    }

    static boolean marks(File f) { return f.getName().equals(INFO) && new File(f.getParentFile(), DATA).isDirectory(); }

    static List<File> files(File dir) {
        List<File> out = new ArrayList<>();
        File[] all = dir.listFiles();
        if (all == null) return out;
        Arrays.sort(all);
        for (File f : all) {
            if (!f.isFile() || (f.getName().startsWith(".") && !f.getName().equals(INFO))) continue;
            out.add(f);
            if (out.size() >= MAX_FILES) break;
        }
        return out;
    }

    static File above(File dir, List<File> volumes) {
        if (dir == null || volumes.contains(dir)) return null;
        return dir.getParentFile();
    }

    static final class Saved {
        final File root;
        final long bytes;

        Saved(File root, long bytes) {
            this.root = root;
            this.bytes = bytes;
        }
    }

    static Saved load(File file) {
        try {
            String[] l = new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8).split("\n");
            if (l.length < 2 || !l[0].startsWith("/")) return null;
            return new Saved(new File(l[0]), Long.parseLong(l[1].trim()));
        } catch (IOException | RuntimeException e) {
            return null;
        }
    }

    static void save(File file, Result r) throws IOException {
        File part = new File(file.getPath() + ".part");
        Files.write(part.toPath(), (r.root.getPath() + "\n" + r.bytes + "\n").getBytes(StandardCharsets.UTF_8));
        Files.move(part.toPath(), file.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
    }
}
