{ config, lib, ... }:

let
  crushConfig = {
    "$schema" = "https://charm.land/crush.json";

    options = {
      disable_default_providers = true;
      disable_provider_auto_update = true;
    };
  } // lib.optionalAttrs (config.martin.agentSurface.crushHooks != { }) {
    hooks = config.martin.agentSurface.crushHooks;
  };
in
{
  xdg.configFile."crush/crush.json".text = builtins.toJSON crushConfig;
}
