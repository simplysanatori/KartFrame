namespace Translator.Core.Mods;

/// <summary>
/// A Riivolution option choice pinned by the distribution spec. Section may be empty,
/// meaning "match any section"; Choice is the 1-based choice index, 0 meaning disabled.
/// </summary>
public sealed record ModRiivolutionOption(string Section, string Option, uint Choice);

/// <summary>
/// What the built game calls itself. The runtime's product provider reads it back
/// (<c>RecompMod::RegisterProduct</c>), so one prebuilt provider serves every pack.
/// Flags: <see cref="RetroRewindFlag"/> keeps upstream's Retro Rewind behaviour,
/// <see cref="RetroWfcFlag"/> marks a pack that goes online through Retro WFC.
/// </summary>
public sealed record ModProductRegistration(
    string Id,
    string DisplayName,
    uint Flags,
    IReadOnlyList<ModCodeWriteRange>? OnlineOnlyCodeWrites = null)
{
    public const uint RetroRewindFlag = 1u;
    public const uint RetroWfcFlag = 2u;
}

/// <summary>
/// A range of the game's code [Start, End) that the pack's own code rewrites at run time to change online
/// behaviour (a login or authentication patch). Translated code never reads those words, so such a write
/// can only reach guest memory; the runtime lets it through there instead of stopping the game, and the
/// patch does not apply (KartFrame's pack builds are offline).
/// </summary>
public readonly record struct ModCodeWriteRange(uint Start, uint End);

/// <summary>
/// The pack-relative directories the runtime mounts over the disc file system.
/// These reach the runtime as <c>RecompMod::RegisterDvdOverlayRoot</c> calls in the
/// generated mod data-patch translation unit, not as a side-car manifest.
/// </summary>
public static class ModDvdOverlayRoots
{
    /// <summary>
    /// The roots to register: a profile's explicit executable-relative overlay root when it has
    /// one (an installed pack outside the executable's directory), else <see cref="Discover"/>.
    /// </summary>
    public static IReadOnlyList<string> Resolve(string? modRoot, string? explicitOverlayRoot) =>
        string.IsNullOrWhiteSpace(explicitOverlayRoot)
            ? Discover(modRoot)
            : [explicitOverlayRoot.Trim().Replace('\\', '/')];

    public static IReadOnlyList<string> Discover(string? modRoot)
    {
        if (string.IsNullOrWhiteSpace(modRoot))
        {
            return [];
        }

        var sourceRoot = Path.GetFullPath(modRoot);
        var packageRoot = Path.GetFileName(sourceRoot.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
        if (string.IsNullOrWhiteSpace(packageRoot))
        {
            return [];
        }

        var candidates = new[]
        {
            (Source: sourceRoot, Package: packageRoot),
            (Source: Path.Combine(sourceRoot, "files"), Package: Path.Combine(packageRoot, "files"))
        };

        return candidates
            .Where(candidate => Directory.Exists(candidate.Source))
            .Select(candidate => candidate.Package.Replace('\\', '/'))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .ToList();
    }
}
