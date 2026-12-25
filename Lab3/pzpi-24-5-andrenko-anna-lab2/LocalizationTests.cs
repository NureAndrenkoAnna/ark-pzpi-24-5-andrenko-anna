using System.Globalization;
using QuestSystem.Api.Domain;
using QuestSystem.Api.Infrastructure.Auth;
using QuestSystem.Api.Infrastructure.Localization;

namespace QuestSystem.Tests;

/// <summary>Локалізація текстів, форматування часу й одиниць, сортування.</summary>
public class LocalizationTests
{
    private readonly LocaleFormatter _formatter = new();

    [Theory]
    [InlineData("en-US", "Hint")]
    [InlineData("en-GB", "Hint")]
    [InlineData("uk", "Підказка")]
    [InlineData("de", "Підказка")]
    public void LocalizedText_ResolvesByRequestLanguage(string language, string expected)
    {
        var text = new LocalizedText { Uk = "Підказка", En = "Hint" };
        Assert.Equal(expected, text.Resolve(language, "uk"));
    }

    [Fact]
    public void LocalizedText_FallsBackToScenarioDefault_WhenTranslationMissing()
    {
        var text = new LocalizedText { Uk = "Лише українською" };
        Assert.Equal("Лише українською", text.Resolve("en-US", "en"));
    }

    [Theory]
    [InlineData(UnitSystem.Metric, "1,5 км")]
    [InlineData(UnitSystem.Imperial, "1640 ярд")]
    [InlineData(UnitSystem.UsCustomary, "4921 фут")]
    public void FormatDistance_UsesUserUnitSystem(UnitSystem units, string expected)
    {
        Assert.Equal(expected, _formatter.FormatDistance(1500, units, new CultureInfo("uk")));
    }

    [Fact]
    public void FormatDistance_InEnglish_UsesEnglishUnitsAndDecimalPoint()
    {
        Assert.Equal("1.5 km", _formatter.FormatDistance(1500, UnitSystem.Metric, new CultureInfo("en-US")));
        Assert.Equal("2.49 mi", _formatter.FormatDistance(4000, UnitSystem.UsCustomary, new CultureInfo("en-US")));
    }

    [Fact]
    public void ToLocal_ConvertsUtcToKyivTime()
    {
        // 18 грудня — зимовий час, UTC+2
        var local = LocaleFormatter.ToLocal(new DateTime(2026, 12, 18, 10, 0, 0, DateTimeKind.Utc), "Europe/Kyiv");
        Assert.Equal(12, local.Hour);
    }

    [Fact]
    public void Sort_UkrainianCulture_PlacesLettersByUkrainianAlphabet()
    {
        var sorted = _formatter.Sort(["Їжак", "Ґанна", "Іван", "Галина", "Євген"], new CultureInfo("uk"));
        Assert.Equal(new[] { "Галина", "Ґанна", "Євген", "Іван", "Їжак" }, sorted);
    }

    [Fact]
    public void Messages_AreReturnedInRequestLanguage()
    {
        TestSupport.WithCulture("en-US", () => Assert.Equal("Session not found.", Messages.Get("SessionNotFound")));
        TestSupport.WithCulture("uk", () => Assert.Equal("Сесію не знайдено.", Messages.Get("SessionNotFound")));
    }

    [Fact]
    public void KeyUtilities_HashIsDeterministicAndKeysAreUnique()
    {
        var key = KeyUtilities.NewDeviceKey();
        Assert.StartsWith("dk_", key);
        Assert.Equal(KeyUtilities.HashKey(key), KeyUtilities.HashKey(key));
        Assert.NotEqual(key, KeyUtilities.NewDeviceKey());
        Assert.Equal(64, KeyUtilities.HashKey(key).Length);
    }
}
