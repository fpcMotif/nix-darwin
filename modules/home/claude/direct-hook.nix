{ lib }:

hook:
let
  argv = lib.splitString " " hook.command;
in
if builtins.match "[$]HOME(/[[:alnum:]_.=-]+)+( [[:alnum:]_./=-]+)*" hook.command == null then hook
else hook // { command = lib.head argv; args = lib.tail argv; }
