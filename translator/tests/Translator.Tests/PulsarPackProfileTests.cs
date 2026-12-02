using System.Security.Cryptography;
using System.Text;
using Translator.Cli.Configuration;
using Translator.Core.Build;
using Translator.Core.Mods;
using Xunit;

namespace Translator.Tests;

// Named Pulsar-pack profiles: pack descriptors beside an installed pack, per-profile shard names,
// and the product registration the runtime reads back.
public sealed class PulsarPackProfileTests
{
    [Fact]
    public void RetroRewindKeepsUpstreamShardNames()
    {
        foreach (var profile in new[] { null, "retro-rewind", "Retro-Rewind" })
        {
            var names = ModShardNames.For(profile);
            Assert.True(names.IsRetroRewind);
            Assert.Equal("retro_mod", names.ModPartition);
            Assert.Equal("retro_portable_sensitive", names.PortableSensitivePartition);
            Assert.Equal("retro_rewind", names.RegistrationProfile);
            Assert.Equal("MKW_MOD_RETRO_REWIND", names.CMakePrefix);
        }
    }

    [Fact]
    public void AnotherPackGetsNamesOfItsOwn()
    {
        var names = ModShardNames.For("deluxe-x");
        Assert.False(names.IsRetroRewind);
        Assert.Equal("deluxe_x", names.Slug);
        Assert.Equal("mod_deluxe_x", names.ModPartition);
        Assert.Equal("mod_deluxe_x_portable_sensitive", names.PortableSensitivePartition);
        Assert.Equal("mod_deluxe_x", names.RegistrationProfile);
        Assert.Equal("MKW_MOD_DELUXE_X", names.CMakePrefix);
    }

    [Fact]
    public void PackDescriptorJoinsTheProjectWithPathsRelativeToItself()
    {
        var root = CreateTempRoot();
        try
        {
            var project = TranslationProjectConfig.Load(WriteProject(root));
            var packDir = Path.Combine(root, "mods", "deluxe-x");
            Directory.CreateDirectory(packDir);
            var descriptor = Path.Combine(packDir, "profile.yml");
            File.WriteAllLines(descriptor, new[]
            {
                "schema_version: 1",
                "id: deluxe-x",
                "version: 10.0",
                "edition: purple",
                "name: Mario Kart Wii Deluxe",
                "code_pul: sd/mkwdx/Binaries/Code.pul",
                "mod_root: sd",
                "overlay_root: ../sd",
                "region: P",
                "module_guest_base: 0x81800000",
                "output: build/mods/deluxe_x_full_cpp",
                "requires_game_id: RMCP01",
                "riivolution:",
                "  xml: riivolution/Deluxe.xml",
                "  options:",
                "    - section: MKW Deluxe",
                "      option: Pack",
                "      choice: 1",
            });

            var profile = project.AddProfileFile(descriptor);

            Assert.Same(profile, project.GetProfile("deluxe-x"));
            Assert.Equal("deluxe-x", profile.Name);
            Assert.Equal("deluxe_x", profile.Slug);
            Assert.Equal("Mario Kart Wii Deluxe", profile.DisplayName);
            Assert.Equal("pulsar", profile.Product);
            Assert.Equal("../sd", profile.OverlayRoot);
            Assert.False(profile.EnableRetroWfc);
            Assert.Equal(Path.Combine(packDir, "sd", "mkwdx", "Binaries", "Code.pul"), profile.CodePul);
            Assert.Equal(Path.Combine(packDir, "sd"), profile.ModRoot);
            Assert.Equal(0x81800000u, profile.ModuleGuestBase);
            Assert.Equal("riivolution/Deluxe.xml", profile.Riivolution!.Xml);
            Assert.Equal(new ProjectRiivolutionOption("MKW Deluxe", "Pack", 1u), profile.Riivolution.Options.Single());
            // The project's own profile is still there.
            Assert.Equal("retro-rewind", project.GetProfile("retro-rewind")!.Product);
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [Fact]
    public void PackDescriptorNamedRetroRewindReplacesTheProjectProfileAndKeepsItsProduct()
    {
        var root = CreateTempRoot();
        try
        {
            var project = TranslationProjectConfig.Load(WriteProject(root));
            var descriptor = Path.Combine(root, "rr.yml");
            File.WriteAllLines(descriptor, new[]
            {
                "id: retro-rewind",
                "code_pul: sd/RetroRewind6/Binaries/Code.pul",
                "mod_root: sd/RetroRewind6",
                "enable_retro_wfc: false",
            });

            var profile = project.AddProfileFile(descriptor);

            Assert.Equal("retro-rewind", profile.Product);
            Assert.Null(profile.DisplayName);
            Assert.Same(profile, project.GetProfile("retro-rewind"));
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [Theory]
    [InlineData("Deluxe-X")]
    [InlineData("deluxe_x")]
    [InlineData("-deluxe")]
    [InlineData("deluxe--x")]
    [InlineData("../x")]
    [InlineData("base")]
    public void PackDescriptorIdsAreFileNameSafe(string id)
    {
        var root = CreateTempRoot();
        try
        {
            var project = TranslationProjectConfig.Load(WriteProject(root));
            var descriptor = Path.Combine(root, "pack.yml");
            File.WriteAllLines(descriptor, new[] { $"id: \"{id}\"", "code_pul: Code.pul" });
            Assert.Throws<InvalidDataException>(() => project.AddProfileFile(descriptor));
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [Fact]
    public void OnlineOnlyCodeWritesAreWordsOrByteRanges()
    {
        var root = CreateTempRoot();
        try
        {
            var project = TranslationProjectConfig.Load(WriteProject(root));
            var descriptor = Path.Combine(root, "pack.yml");
            File.WriteAllLines(descriptor, new[]
            {
                "id: deluxe-x",
                "online_only_code_writes:",
                "  - \"0x800EE3A8\"",
                "  - \"0x800EDE84+76\"",
            });
            var profile = project.AddProfileFile(descriptor);
            Assert.Equal(
                new[] { new ModCodeWriteRange(0x800EE3A8u, 0x800EE3ACu), new ModCodeWriteRange(0x800EDE84u, 0x800EDED0u) },
                profile.OnlineOnlyCodeWrites);

            File.WriteAllLines(descriptor, new[] { "id: deluxe-x", "online_only_code_writes:", "  - \"0x90000000\"" });
            var error = Assert.Throws<InvalidDataException>(() => project.AddProfileFile(descriptor));
            Assert.Contains("online_only_code_writes", error.Message, StringComparison.Ordinal);
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [Fact]
    public void UnknownProductIsRejected()
    {
        var root = CreateTempRoot();
        try
        {
            var project = TranslationProjectConfig.Load(WriteProject(root));
            var descriptor = Path.Combine(root, "pack.yml");
            File.WriteAllLines(descriptor, new[] { "id: some-pack", "product: ctgp" });
            var error = Assert.Throws<InvalidDataException>(() => project.AddProfileFile(descriptor));
            Assert.Contains("product", error.Message, StringComparison.Ordinal);
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [Fact]
    public void ExplicitOverlayRootWinsOverTheModRootsFolderName()
    {
        var root = CreateTempRoot();
        try
        {
            var pack = Path.Combine(root, "RetroRewind6");
            Directory.CreateDirectory(pack);
            Assert.Equal(new[] { "RetroRewind6" }, ModDvdOverlayRoots.Resolve(pack, null));
            Assert.Equal(new[] { "../sd/RetroRewind6" }, ModDvdOverlayRoots.Resolve(pack, "..\\sd\\RetroRewind6"));
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [Fact]
    public void ShardGraphForAnotherPackUsesItsOwnNamesAndLeavesRetroRewindsEmpty()
    {
        var root = Path.Combine(Path.GetTempPath(), $"translator-pack-shards-{Guid.NewGuid():N}");
        try
        {
            var (options, output) = WriteShardFixture(root);

            var result = TranslatedBuildShardEmitter.Emit(options with { ModProfile = "deluxe-x" });

            Assert.Equal(1, result.ModFunctionCount);
            Assert.Equal(1, result.ModShardCount);
            Assert.True(Directory.Exists(Path.Combine(output, "mod_deluxe_x")));
            Assert.True(Directory.Exists(Path.Combine(output, "mod_deluxe_x_portable_sensitive")));
            Assert.True(Directory.Exists(Path.Combine(output, "mod_deluxe_x_dispatch")));
            Assert.False(Directory.Exists(Path.Combine(output, "retro_mod")));
            Assert.False(Directory.Exists(Path.Combine(output, "retro_rewind_dispatch")));
            var dispatch = File.ReadAllText(Directory.GetFiles(Path.Combine(output, "mod_deluxe_x_dispatch"), "*.cpp").Single());
            Assert.Contains("kTable{\"mod_deluxe_x\"", dispatch);

            var cmake = File.ReadAllText(result.CMakeManifestPath);
            Assert.Contains("set(MKW_MOD_PROFILES \"deluxe_x\")", cmake);
            Assert.Contains("set(MKW_MOD_DELUXE_X_ID \"deluxe-x\")", cmake);
            Assert.Contains("set(MKW_MOD_DELUXE_X_FUNCTION_COUNT 1)", cmake);
            Assert.Contains("set(MKW_HAVE_RETRO_REWIND_SHARDS OFF)", cmake);
            Assert.Matches("set\\(MKW_MOD_DELUXE_X_SHARDS\\n  \"[^\"]*/mod_deluxe_x/", cmake);
            Assert.Matches("set\\(MKW_MOD_DELUXE_X_EXTRA_SOURCES\\n  \"[^\"]*/mod_data_patches\\.cpp\"", cmake);
            Assert.Contains("set(MKW_RETRO_MOD_SHARDS\n)", cmake);
            Assert.Contains("set(MKW_RETRO_REGISTRATION_SOURCES\n)", cmake);
        }
        finally
        {
            if (Directory.Exists(root)) Directory.Delete(root, recursive: true);
        }
    }

    [Fact]
    public void ShardGraphForRetroRewindCarriesBothItsLegacyAndItsProfileNames()
    {
        var root = Path.Combine(Path.GetTempPath(), $"translator-pack-shards-{Guid.NewGuid():N}");
        try
        {
            var (options, output) = WriteShardFixture(root);

            var result = TranslatedBuildShardEmitter.Emit(options);

            Assert.True(Directory.Exists(Path.Combine(output, "retro_mod")));
            var cmake = File.ReadAllText(result.CMakeManifestPath);
            Assert.Contains("set(MKW_HAVE_RETRO_REWIND_SHARDS ON)", cmake);
            Assert.Contains("set(MKW_MOD_PROFILES \"retro_rewind\")", cmake);
            Assert.Matches("set\\(MKW_RETRO_MOD_SHARDS\\n  \"[^\"]*/retro_mod/", cmake);
            Assert.Matches("set\\(MKW_MOD_RETRO_REWIND_SHARDS\\n  \"[^\"]*/retro_mod/", cmake);
        }
        finally
        {
            if (Directory.Exists(root)) Directory.Delete(root, recursive: true);
        }
    }

    [Fact]
    public void ShardGraphWithoutAModNamesNoPack()
    {
        var root = Path.Combine(Path.GetTempPath(), $"translator-pack-shards-{Guid.NewGuid():N}");
        try
        {
            var (options, _) = WriteShardFixture(root);

            var result = TranslatedBuildShardEmitter.Emit(options with { RetroResolvedProfilePath = null, RetroCppDirectory = null });

            var cmake = File.ReadAllText(result.CMakeManifestPath);
            Assert.Contains("set(MKW_MOD_PROFILES \"\")", cmake);
            Assert.Contains("set(MKW_HAVE_RETRO_REWIND_SHARDS OFF)", cmake);
        }
        finally
        {
            if (Directory.Exists(root)) Directory.Delete(root, recursive: true);
        }
    }

    private static (TranslatedBuildShardOptions Options, string Output) WriteShardFixture(string root)
    {
        var functions = Path.Combine(root, "functions");
        var native = Path.Combine(root, "runtime", "src");
        var mod = Path.Combine(root, "mod", "cpp");
        var output = Path.Combine(root, "out");
        Directory.CreateDirectory(native);
        const string caller = """
            #include "abi_bridge.h"
            extern "C" void func_80001000(CpuContext* ctx) {
                InvokeDirectCpu<0x80002000u>(ctx);
            }
            // RECOMP_REGISTRATION base 0x80001000 func_80001000 preserves=true fpr_mask=0x00000000
            """;
        const string target = """
            #include "abi_bridge.h"
            extern "C" void func_80002000(CpuContext*) {}
            // RECOMP_REGISTRATION base 0x80002000 func_80002000 preserves=true fpr_mask=0x00000000
            """;
        Write(Path.Combine(functions, "func_80001000.cpp"), caller);
        Write(Path.Combine(functions, "func_80002000.cpp"), target);
        Write(Path.Combine(native, "none.cpp"), "// no native overrides\n");
        Write(Path.Combine(mod, "rr_80002000.cpp"), """
            #include "abi_bridge.h"
            extern "C" void rr_80002000(CpuContext*) {}
            // RECOMP_REGISTRATION mod 0x80002000 rr_80002000 "rr_80002000" preserves=false fpr_mask=0x00004000 priority=100 module_id=7
            """);
        Write(Path.Combine(mod, "mod_data_patches.cpp"), "// registration only\n");

        var metadataPath = Path.Combine(root, "base_output.json");
        BaseTranslationOutputMetadataFile.WriteIfChangedAtomic(metadataPath,
            BaseTranslationOutputMetadata.Create([
                Metadata("func_80001000.cpp", 0x80001000u, caller),
                Metadata("func_80002000.cpp", 0x80002000u, target)
            ], TranslationQualityMetadata.Clean, "identity"));
        var resolvedPath = Path.Combine(root, "mod", "resolved_dispatch_profile.json");
        Write(resolvedPath, """
            {"Entries":[
              {"Address":2147487744,"Symbol":"func_80001000","Name":"func_80001000","Kind":"base","Priority":0,"DirectCallAvailable":true,"PreservesNonvolatileFprs":true,"NonvolatileFprWriteMask":0,"MustRemainDynamicallyDispatchable":false},
              {"Address":2147491840,"Symbol":"rr_80002000","Name":"rr_80002000","Kind":"rr","Priority":100,"DirectCallAvailable":true,"PreservesNonvolatileFprs":false,"NonvolatileFprWriteMask":16384,"MustRemainDynamicallyDispatchable":true}
            ]}
            """);
        return (new TranslatedBuildShardOptions(
            metadataPath, functions, output, native,
            resolvedPath, mod, BaseShardCount: 1, ModShardCount: 1, RegistrationShardCount: 1), output);
    }

    private static BaseTranslationFunctionMetadata Metadata(string path, uint address, string content)
    {
        var bytes = Encoding.UTF8.GetBytes(content);
        return new BaseTranslationFunctionMetadata(
            path, bytes.Length, Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant(), address, []);
    }

    private static void Write(string path, string content)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, content, new UTF8Encoding(false));
    }

    private static string WriteProject(string root)
    {
        File.WriteAllBytes(Path.Combine(root, "main.dol"), new byte[0x100]);
        var path = Path.Combine(root, "recomp.yml");
        File.WriteAllLines(path, new[]
        {
            "schema_version: 1",
            "workspace_root: .",
            "project:",
            "  id: pack-test",
            "inputs:",
            "  dol:",
            "    path: main.dol",
            "translation:",
            "  entry_points:",
            "    - 0x80001000",
            "profiles:",
            "  retro-rewind:",
            "    enabled: true",
            "    code_pul: PulsarPacks/RetroRewind6/Binaries/Code.pul",
        });
        return path;
    }

    private static string CreateTempRoot()
    {
        var root = Path.Combine(Path.GetTempPath(), $"translator-pack-{Guid.NewGuid():N}");
        Directory.CreateDirectory(root);
        return root;
    }
}
