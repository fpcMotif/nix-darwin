{ pkgs, ... }:

rec {
  assertTest = name: condition: message: {
    __isPureTest = true;
    inherit name condition message;
  };

  # Bundle several test derivations into one aggregate derivation.
  testSuite = suiteName: tests:
    let
      pure = builtins.filter (t: t.__isPureTest or false) tests;
      drvs = builtins.filter (t: !(t.__isPureTest or false)) tests;
      failures = builtins.filter (t: !t.condition) pure;
      script =
        if failures == [ ] then ''
          echo "PASS test-suite ${suiteName} (${toString (builtins.length tests)} cases)"
          touch $out
        ''
        else
          pkgs.lib.concatMapStringsSep "\n"
            (t: ''
              printf '%s\n' ${pkgs.lib.escapeShellArg "FAIL ${t.name}"} ${pkgs.lib.escapeShellArg t.message}
            '')
            failures
          + "\nexit 1\n";
    in
    pkgs.runCommandLocal "test-suite-${suiteName}"
      {
        passthru.tests = tests;
        buildInputs = drvs;
      }
      script;
}
