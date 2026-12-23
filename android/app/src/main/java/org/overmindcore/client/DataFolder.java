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

final class DataFolder {
    static final String DATA = "SC2Data";
    private static final String INFO = ".build.info";
    private static final int MAX_CHILDREN = 400;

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

    static Result check(File root, boolean deep) {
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

        for (Map.Entry<Integer, Long> a : archives.entrySet()) {
            if (!readable(new File(root, archive(a.getKey())), a.getValue())) {
                return new Result(State.UNREADABLE, root, archive(a.getKey()), version, bytes);
            }
        }
        TreeMap<Integer, Long> needed = new TreeMap<>();
        for (String name : tables.values()) {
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
            if (size < n.getValue()) return new Result(State.DAMAGED, root, archive(n.getKey()), version, bytes);
        }
        return new Result(State.COMPLETE, root, "", version, bytes);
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

    static void readTable(byte[] raw, Map<Integer, Long> needed) {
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
            int archive = (int) (packed >>> bits);
            long last = (packed & ((1L << bits) - 1)) + size;
            Long old = needed.get(archive);
            if (old == null || old < last) needed.put(archive, last);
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
