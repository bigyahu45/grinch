package grinch.inject;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.TreeSet;
import java.util.stream.Stream;
import org.objectweb.asm.*;

/** The mod (mixins) and Grinch.exe (GamePatcher) must hook the same methods, and patched code must verify. */
public final class InjectHooksTest {
    public static final class Sample { // stand-in for a game class; hooks below use the JDK
        static int loops(int n) { do { n--; } while (n > 0); return n; }
        static String text(String s) { return s; }
    }

    public static void main(String[] args) throws Exception {
        Set<String> mixins = new TreeSet<>(), patches = new TreeSet<>();
        try (Stream<Path> files = Files.list(Path.of(args[0]))) {
            for (Path f : files.filter(p -> p.toString().endsWith(".class")).toList()) collect(Files.readAllBytes(f), mixins);
        }
        for (GamePatcher.Hook h : GamePatcher.ALL) patches.add(h.owner() + "." + h.method());
        if (mixins.isEmpty() || !mixins.equals(patches)) throw new AssertionError("mixins " + mixins + "\npatches " + patches);

        byte[] sample;
        try (var in = InjectHooksTest.class.getResourceAsStream("InjectHooksTest$Sample.class")) { sample = in.readAllBytes(); }
        // "loops" begins with a branch target: our frame must not collide with its own
        GamePatcher.Hook cancel = new GamePatcher.Hook("cancel", "", "loops(I)I", false, mv -> {
            Label go = new Label();
            mv.visitVarInsn(Opcodes.ILOAD, 0);
            mv.visitJumpInsn(Opcodes.IFEQ, go);
            mv.visitInsn(Opcodes.ICONST_5);
            mv.visitInsn(Opcodes.IRETURN);
            mv.visitLabel(go);
            mv.visitFrame(Opcodes.F_SAME, 0, null, 0, null);
            mv.visitInsn(Opcodes.NOP);
        });
        GamePatcher.Hook trim = new GamePatcher.Hook("trim", "", "text(Ljava/lang/String;)Ljava/lang/String;", false, mv -> {
            mv.visitVarInsn(Opcodes.ALOAD, 0);
            mv.visitMethodInsn(Opcodes.INVOKEVIRTUAL, "java/lang/String", "trim", "()Ljava/lang/String;", false);
            mv.visitVarInsn(Opcodes.ASTORE, 0);
        });
        Set<String> placed = new HashSet<>();
        byte[] out = GamePatcher.patch(sample, List.of(cancel, trim), placed);
        Class<?> c = new ClassLoader(null) { Class<?> load() { return defineClass(null, out, 0, out.length); } }.load();
        var loops = c.getDeclaredMethod("loops", int.class);
        var text = c.getDeclaredMethod("text", String.class);
        loops.setAccessible(true); text.setAccessible(true);
        if (placed.size() != 2 || (int) loops.invoke(null, 3) != 5 || (int) loops.invoke(null, 0) != -1 || !text.invoke(null, " x ").equals("x"))
            throw new AssertionError("patched code behaves differently");
        System.out.println(patches.size() + " hooks agree");
    }

    private static void collect(byte[] mixin, Set<String> out) {
        String[] target = new String[1];
        new ClassReader(mixin).accept(new ClassVisitor(Opcodes.ASM9) {
            @Override public AnnotationVisitor visitAnnotation(String desc, boolean visible) {
                return values(desc.endsWith("/Mixin;"), "targets", v -> target[0] = v.replace('.', '/'));
            }
            @Override public MethodVisitor visitMethod(int a, String n, String d, String s, String[] e) {
                return new MethodVisitor(Opcodes.ASM9) {
                    @Override public AnnotationVisitor visitAnnotation(String desc, boolean visible) {
                        return values(desc.contains("/injection/"), "method", v -> out.add(target[0] + "." + v));
                    }
                };
            }
        }, 0);
    }

    private static AnnotationVisitor values(boolean wanted, String key, java.util.function.Consumer<String> to) {
        return !wanted ? null : new AnnotationVisitor(Opcodes.ASM9) {
            @Override public AnnotationVisitor visitArray(String name) {
                return !name.equals(key) ? null : new AnnotationVisitor(Opcodes.ASM9) {
                    @Override public void visit(String n, Object v) { to.accept((String) v); }
                };
            }
        };
    }
}
