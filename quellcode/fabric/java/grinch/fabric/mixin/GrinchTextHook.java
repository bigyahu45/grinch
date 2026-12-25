package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.ModifyVariable;

@Mixin(targets = "net.minecraft.class_5223", remap = false)
abstract class GrinchTextHook {
    // every string the game turns into glyphs goes through here
    @ModifyVariable(
        method = "method_27473(Ljava/lang/String;ILnet/minecraft/class_2583;Lnet/minecraft/class_2583;Lnet/minecraft/class_5224;)Z",
        at = @At("HEAD"), argsOnly = true, ordinal = 0, remap = false, require = 0)
    private static String grinch$mask(String text) {
        return GrinchClient.mask(text);
    }
}
