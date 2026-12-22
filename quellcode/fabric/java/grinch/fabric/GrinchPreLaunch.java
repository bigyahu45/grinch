package grinch.fabric;

import net.fabricmc.loader.api.entrypoint.PreLaunchEntrypoint;

public final class GrinchPreLaunch implements PreLaunchEntrypoint {
    @Override
    public void onPreLaunch() {
        Updater.start();
    }
}
