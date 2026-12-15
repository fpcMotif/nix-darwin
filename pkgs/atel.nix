{ lib
, buildGoModule
, fetchFromGitHub
}:

buildGoModule {
  pname = "atel";
  version = "0-unstable-2026-12-14";

  src = fetchFromGitHub {
    owner = "grahamhelton";
    repo = "atel";
    rev = "33cec48b66efe43659087c74a75d5e0455596f25";
    hash = "sha256-JZTBNCBcvoIlQf63S3GkDGhXHy8aeY+1oYlOoknwgd0=";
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
