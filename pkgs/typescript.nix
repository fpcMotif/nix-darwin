{ lib
, buildGo127Module
, fetchFromGitHub
, versionCheckHook
,
}:

buildGo127Module (finalAttrs: {
  pname = "typescript";
  version = "7.2.0-dev";

  __structuredAttrs = true;

  src = fetchFromGitHub {
    owner = "microsoft";
    repo = "typescript";
    rev = "e2be4a6d4dec8c1cf4de2789d2a1e0f09a605a96";
    hash = "sha256-Te+BDXzsDLMdz5KFlRS1/7aXZzxPErYiVa0tHt4oNdo=";
  };

  modRoot = "tsc";

  vendorHash = "sha256-uOK8ZM6oSDhUNXRIoz49zntm6r9A4PUjyNw3bJvYCoA=";

  tags = [ "noembed" ];

  ldflags = [
    "-s"
    "-w"
  ];

  env.CGO_ENABLED = 0;
  env.GOWORK = "off";

  subPackages = [
    "cmd/tsc"
  ];

  # When built with the "noembed" tag, the executable must be under "lib/${pname}/" to resolve its paths.
  postInstall = ''
    lib_dir="$out/lib/${finalAttrs.pname}"
    mkdir -p "$lib_dir"
    cp -r internal/bundled/libs/. "$lib_dir"

    mv "$out/bin/tsc" "$lib_dir/tsc"
    ln -s "$lib_dir/tsc" "$out/bin/tsc"
  '';

  nativeInstallCheckInputs = [
    versionCheckHook
  ];
  doInstallCheck = true;

  meta = {
    description = "Superset of JavaScript that compiles to clean JavaScript output";
    homepage = "https://www.typescriptlang.org/";
    license = lib.licenses.asl20;
    mainProgram = "tsc";
  };
})
