{ lib
, buildGoModule
, fetchFromGitHub
}:

buildGoModule {
  pname = "atel";
  version = "0-unstable-2026-12-15";

  src = fetchFromGitHub {
    owner = "grahamhelton";
    repo = "atel";
    rev = "ea29a4fff812169c3843ebdc605c0f29469c4d1e";
    hash = "sha256-rF0gsMsHbyuEaDqmTxs18SL93y+/asmPxaGBV2NEs5Y=";
  };

  vendorHash = "sha256-Iebe5Kd67jR7W/VLn86PzKCQFj+0UC59u7LILktWYj8=";

  subPackages = [ "cmd/atel" ];

  doCheck = true;

  meta = {
    description = "Project-local agent telemetry stored in SQLite";
    homepage = "https://github.com/grahamhelton/atel";
    license = lib.licenses.mit;
    mainProgram = "atel";
    platforms = lib.platforms.unix;
  };
}
