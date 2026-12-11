{ lib
, buildGoModule
}:

buildGoModule {
  pname = "swarm-run";
  version = "0.1.0";

  src = ../tools/swarm-run;

  vendorHash = null;

  doCheck = true;

  meta = {
    description = "Parallel DAG and fanout shard runner with completeness checks and resume";
    license = lib.licenses.mit;
    mainProgram = "swarm-run";
    platforms = lib.platforms.unix;
  };
}
