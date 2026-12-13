{
  description = "FEZ: a Forth programmable virtual analog synth engine";

  # Nix is optional: the Makefile is the build, and `make` works without any of this. The flake only pins the tools.
  #   nix build          the desktop app, in ./result/bin/fez (the tests run first)
  #   nix run            build and start it
  #   nix develop        a shell with a compiler, make and SDL2, for `make test`, `make && build/fez` and the tools
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" "x86_64-darwin" "aarch64-darwin" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});

      # The Makefile asks sdl2-config for SDL's flags. The sdl2-config that nixpkgs ships with SDL2 (sdl2-compat) prints an
      # empty prefix ("-I/SDL2"), so this stand-in answers the same two questions from pkg-config instead.
      sdl2Config = pkgs: pkgs.writeShellScriptBin "sdl2-config" ''
        case "$1" in
          --cflags) exec ${pkgs.pkg-config}/bin/pkg-config --cflags sdl2 ;;
          --libs)   exec ${pkgs.pkg-config}/bin/pkg-config --libs sdl2 ;;
          *)        echo "sdl2-config: only --cflags and --libs" >&2; exit 1 ;;
        esac
      '';
      tools = pkgs: [ pkgs.gnumake pkgs.pkg-config (sdl2Config pkgs) ];
    in {
      packages = forAll (pkgs: rec {
        fez = pkgs.stdenv.mkDerivation {
          pname = "fez";
          version = nixpkgs.lib.removeSuffix "\n" (builtins.readFile ./VERSION);
          src = self;
          nativeBuildInputs = tools pkgs;
          buildInputs = [ pkgs.SDL2 ];
          buildPhase = "make fez";
          doCheck = true;
          checkPhase = "make test";
          installPhase = "make install PREFIX=$out";
          meta = {
            description = "A Forth programmable virtual analog synth engine";
            homepage = "https://github.com/jonphilpott/fez";
            license = nixpkgs.lib.licenses.mit;
            mainProgram = "fez";
            platforms = systems;
          };
        };
        default = fez;
      });

      devShells = forAll (pkgs: {
        default = pkgs.mkShell {
          inputsFrom = [ self.packages.${pkgs.stdenv.hostPlatform.system}.fez ];
        };
      });
    };
}
