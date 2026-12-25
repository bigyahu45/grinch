package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import net.minecraft.class_2720;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "net.minecraft.class_8673", remap = false)
abstract class GrinchPackHook {
    @Inject(method = "method_52784(Lnet/minecraft/class_2720;)V", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private void grinch$skipPack(class_2720 packet, CallbackInfo ci) {
        if (GrinchClient.refusePack(this, packet.comp_2158())) ci.cancel();
    }
}
