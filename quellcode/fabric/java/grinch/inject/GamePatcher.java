package grinch.inject;

import java.lang.instrument.ClassFileTransformer;
import java.lang.instrument.Instrumentation;
import java.security.ProtectionDomain;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassVisitor;
import org.objectweb.asm.ClassWriter;
import org.objectweb.asm.Label;
import org.objectweb.asm.MethodVisitor;
import org.objectweb.asm.Opcodes;

/**
 * The hooks of grinch.fabric.mixin for classes that are already loaded. One entry per mixin method: a
 * change there belongs here too (tests/InjectHooksTest compares the targets). Only method bodies change,
 * which is all the JVM allows for a loaded class.
 */
final class GamePatcher implements ClassFileTransformer, Opcodes {
    private static final String CLIENT = "grinch/fabric/GrinchClient", HOOKS = "grinch/fabric/InjectHooks", AMBIENCE = "grinch/fabric/Ambience";

    interface Code { void emit(MethodVisitor mv); }

    /** atReturn: before every return, otherwise at the start of the method. */
    record Hook(String name, String owner, String method, boolean atReturn, Code code) {}

    static final List<Hook> ALL = List.of(
        new Hook("flipFrame", "com/mojang/blaze3d/systems/RenderSystem", "flipFrame(Lnet/minecraft/class_1041;Lnet/minecraft/class_10219;)V", false,
            mv -> call(mv, CLIENT, "beforePresent", "()V")),
        new Hook("close", "net/minecraft/class_310", "close()V", false, mv -> call(mv, CLIENT, "stop", "()V")),
        new Hook("camera", "net/minecraft/class_4184", "method_19321(Lnet/minecraft/class_1937;Lnet/minecraft/class_1297;ZZF)V", false, mv -> keep(mv, 0)),
        new Hook("camera", "net/minecraft/class_4184", "method_19321(Lnet/minecraft/class_1937;Lnet/minecraft/class_1297;ZZF)V", true,
            mv -> call(mv, HOOKS, "camera", "()V")),
        new Hook("turn", "net/minecraft/class_1297", "method_5872(DD)V", false, mv -> {
            mv.visitVarInsn(ALOAD, 0);
            mv.visitVarInsn(DLOAD, 1);
            mv.visitVarInsn(DLOAD, 3);
            call(mv, CLIENT, "turnCamera", "(Ljava/lang/Object;DD)Z");
            returnIfTrue(mv, RETURN, 0);
        }),
        new Hook("bucket", "net/minecraft/class_1755", "method_7731(Lnet/minecraft/class_1309;Lnet/minecraft/class_1937;Lnet/minecraft/class_2338;Lnet/minecraft/class_3965;)Z", false, mv -> keep(mv, 3)),
        new Hook("bucket", "net/minecraft/class_1755", "method_7731(Lnet/minecraft/class_1309;Lnet/minecraft/class_1937;Lnet/minecraft/class_2338;Lnet/minecraft/class_3965;)Z", true, mv -> {
            mv.visitInsn(DUP);
            call(mv, HOOKS, "bucket", "(Z)V");
        }),
        new Hook("chat", "net/minecraft/class_338", "method_75804(Lnet/minecraft/class_332;Lnet/minecraft/class_327;IIIZZ)V", false, mv -> {
            mv.visitVarInsn(ILOAD, 6);
            call(mv, CLIENT, "hideChat", "(Z)Z");
            returnIfTrue(mv, RETURN, 0);
        }),
        off("hurt-cam", 1, "net/minecraft/class_757", "method_3198(Lnet/minecraft/class_4587;F)V", RETURN, 0),
        off("fire", 2, "net/minecraft/class_4603", "method_23070(Lnet/minecraft/class_4587;Lnet/minecraft/class_4597;Lnet/minecraft/class_1058;)V", RETURN, 0),
        off("particles", 4, "net/minecraft/class_702", "method_3058(Lnet/minecraft/class_703;)V", RETURN, 0),
        off("background-tint", 8, "net/minecraft/class_437", "method_52752(Lnet/minecraft/class_332;)V", RETURN, 0),
        off("loading", 16, "net/minecraft/class_11653", "method_72902()Z", IRETURN, 1),
        off("scoreboard", 32, "net/minecraft/class_329", "method_55803(Lnet/minecraft/class_332;Lnet/minecraft/class_9779;)V", RETURN, 0),
        off("title", 64, "net/minecraft/class_329", "method_55801(Lnet/minecraft/class_332;Lnet/minecraft/class_9779;)V", RETURN, 0),
        off("hotbar-text", 128, "net/minecraft/class_329", "method_1749(Lnet/minecraft/class_332;)V", RETURN, 0),
        off("item-bounce", 256, "net/minecraft/class_1799", "method_7965()I", IRETURN, 0),
        new Hook("fog", "net/minecraft/class_11398", "method_42591(Lnet/minecraft/class_7285;Lnet/minecraft/class_4184;Lnet/minecraft/class_638;FLnet/minecraft/class_9779;)V", false, mv -> keep(mv, 1)),
        new Hook("fog", "net/minecraft/class_11398", "method_42591(Lnet/minecraft/class_7285;Lnet/minecraft/class_4184;Lnet/minecraft/class_638;FLnet/minecraft/class_9779;)V", true, mv -> call(mv, HOOKS, "fog", "()V")),
        new Hook("fog-color", "net/minecraft/class_11398", "method_71654(Lnet/minecraft/class_638;Lnet/minecraft/class_4184;IF)I", true, mv -> call(mv, AMBIENCE, "fogColor", "(I)I")),
        new Hook("sky", "net/minecraft/class_9975", "method_74926(Lnet/minecraft/class_638;FLnet/minecraft/class_4184;Lnet/minecraft/class_12076;)V", false, mv -> keep(mv, 4)),
        new Hook("sky", "net/minecraft/class_9975", "method_74926(Lnet/minecraft/class_638;FLnet/minecraft/class_4184;Lnet/minecraft/class_12076;)V", true, mv -> call(mv, HOOKS, "sky", "()V")),
        new Hook("day-time", "net/minecraft/class_1937", "method_8532()J", true, mv -> {
            mv.visitVarInsn(ALOAD, 0); // "this" of a method without branches is still there at its return
            call(mv, HOOKS, "dayTime", "(JLjava/lang/Object;)J");
        }),
        new Hook("resource-pack", "net/minecraft/class_8673", "method_52784(Lnet/minecraft/class_2720;)V", false, mv -> {
            mv.visitVarInsn(ALOAD, 0);
            mv.visitVarInsn(ALOAD, 1);
            call(mv, HOOKS, "pack", "(Ljava/lang/Object;Ljava/lang/Object;)Z");
            returnIfTrue(mv, RETURN, 0);
        }),
        new Hook("text", "net/minecraft/class_5223", "method_27473(Ljava/lang/String;ILnet/minecraft/class_2583;Lnet/minecraft/class_2583;Lnet/minecraft/class_5224;)Z", false, mv -> {
            mv.visitVarInsn(ALOAD, 0); // static method: the text is local 0
            call(mv, CLIENT, "mask", "(Ljava/lang/String;)Ljava/lang/String;");
            mv.visitVarInsn(ASTORE, 0);
        }));

    private static Hook off(String name, int flag, String owner, String method, int ret, int value) {
        return new Hook(name, owner, method, false, mv -> {
            mv.visitIntInsn(SIPUSH, flag);
            call(mv, CLIENT, "off", "(I)Z");
            returnIfTrue(mv, ret, value);
        });
    }

    // At a return the compiler may have dropped the parameters from the frame (VerifyError on loading
    // them there): hand them over at the start instead.
    private static void keep(MethodVisitor mv, int local) {
        mv.visitVarInsn(ALOAD, local);
        call(mv, HOOKS, "keep", "(Ljava/lang/Object;)V");
    }

    private static void call(MethodVisitor mv, String owner, String name, String desc) {
        mv.visitMethodInsn(INVOKESTATIC, owner, name, desc, false);
    }

    private static void returnIfTrue(MethodVisitor mv, int ret, int value) {
        Label go = new Label();
        mv.visitJumpInsn(IFEQ, go);
        if (ret != RETURN) mv.visitInsn(ICONST_0 + value);
        mv.visitInsn(ret);
        mv.visitLabel(go);
        mv.visitFrame(F_SAME, 0, null, 0, null); // same locals as on entry
        mv.visitInsn(NOP);                       // the method may start with a frame of its own
    }

    private final ClassLoader game;
    private final Map<String, List<Hook>> byClass = new LinkedHashMap<>();
    private final Set<String> done = new HashSet<>();

    GamePatcher(ClassLoader game) {
        this.game = game;
        for (Hook h : ALL) byClass.computeIfAbsent(h.owner(), k -> new ArrayList<>()).add(h);
    }

    /** Returns the names of the hooks that could not be placed. */
    List<String> install(Instrumentation inst) {
        inst.addTransformer(this, true);
        for (String owner : byClass.keySet()) {
            try {
                inst.retransformClasses(Class.forName(owner.replace('/', '.'), false, game));
            } catch (Throwable e) { // one class less, the others still work
                synchronized (done) { for (Hook h : byClass.get(owner)) done.remove(h.name()); }
                System.out.println("[Grinch] inject: " + owner + ": " + e);
            }
        }
        List<String> missing = new ArrayList<>();
        synchronized (done) { for (Hook h : ALL) if (!done.contains(h.name()) && !missing.contains(h.name())) missing.add(h.name()); }
        return missing;
    }

    @Override
    public byte[] transform(ClassLoader loader, String name, Class<?> type, ProtectionDomain domain, byte[] bytes) {
        List<Hook> hooks = loader == game && name != null ? byClass.get(name) : null;
        if (hooks == null) return null;
        try {
            Set<String> placed = new HashSet<>();
            byte[] out = patch(bytes, hooks, placed);
            synchronized (done) { done.addAll(placed); }
            return out;
        } catch (Throwable e) {
            System.out.println("[Grinch] inject: " + name + " not patched: " + e);
            return null;
        }
    }

    static byte[] patch(byte[] bytes, List<Hook> hooks, Set<String> placed) {
        ClassReader reader = new ClassReader(bytes);
        ClassWriter writer = new ClassWriter(reader, ClassWriter.COMPUTE_MAXS);
        reader.accept(new ClassVisitor(ASM9, writer) {
            @Override
            public MethodVisitor visitMethod(int access, String name, String desc, String signature, String[] exceptions) {
                MethodVisitor mv = super.visitMethod(access, name, desc, signature, exceptions);
                for (Hook h : hooks) {
                    if (!h.method().equals(name + desc)) continue;
                    placed.add(h.name());
                    mv = new MethodVisitor(ASM9, mv) {
                        @Override public void visitCode() {
                            super.visitCode();
                            if (!h.atReturn()) h.code().emit(mv);
                        }
                        @Override public void visitInsn(int opcode) {
                            if (h.atReturn() && opcode >= IRETURN && opcode <= RETURN) h.code().emit(mv);
                            super.visitInsn(opcode);
                        }
                    };
                }
                return mv;
            }
        }, 0);
        return writer.toByteArray();
    }
}
