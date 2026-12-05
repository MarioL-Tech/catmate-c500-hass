{
  description = "catmate-c500-hass";

  inputs = {
    nixpkgs.url = "github:nixos/nixpkgs?ref=nixos-unstable";
    flake-parts = {
      url = "github:hercules-ci/flake-parts";
      inputs.nixpkgs-lib.follows = "nixpkgs";
    };
    zig.url = "github:silversquirl/zig-flake";
    zls = {
      url = "github:zigtools/zls";
      inputs = {
        nixpkgs.follows = "nixpkgs";
        zig-flake.follows = "zig";
      };
    };
    zon2nix.url = "github:nix-community/zon2nix";
    esp-idf.url = "github:Cbeck527/esp-idf-nix";
  };

  outputs =
    inputs@{
      flake-parts,
      zig,
      zls,
      zon2nix,
      esp-idf,
      ...
    }:
    let
      mkZig = system: zig.packages.${system}.zig_0_17_1;
    in
    flake-parts.lib.mkFlake { inherit inputs; } {
      systems = [
        "x86_64-linux"
        "aarch64-linux"
        "aarch64-darwin"
      ];

      perSystem =
        { system, pkgs, ... }:
        let
          zig = mkZig system;
          sdk =
            (esp-idf.lib.mkEspIdfEnv {
              inherit system;
              version = "5.5.6";
            }).devShells.full;
        in
        {
          devShells.default = pkgs.mkShell {
            inputsFrom = [ sdk ];
            env = {
              inherit (sdk)
                IDF_PATH
                ESP_IDF_VERSION
                ESP_ROM_ELF_DIR
                OPENOCD_SCRIPTS
                ;
              IDF_TARGET = "esp32h2";
            };

            buildInputs = [
              zig
              zls.packages.${system}.zls
              zon2nix.packages.${system}.default
            ];
          };
        };
    };
}
