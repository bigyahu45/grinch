package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import net.minecraft.class_327;
import net.minecraft.class_332;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "net.minecraft.class_338", remap = false)
abstract class GrinchChatHook {
    @Inject(
        method = "method_75804(Lnet/minecraft/class_332;Lnet/minecraft/class_327;IIIZZ)V",
        at = @At("HEAD"),
        cancellable = true,
        remap = false,
        require = 0
    )
    private void grinch$hide(class_332 context, class_327 font, int tick, int mouseX, int mouseY,
                             boolean focused, boolean unused, CallbackInfo ci) {
        if (GrinchClient.hideChat(focused)) ci.cancel();
    }
}
