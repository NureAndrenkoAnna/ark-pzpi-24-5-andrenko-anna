using QuestSystem.Api.Domain;
using QuestSystem.Api.Dtos;
using QuestSystem.Api.Infrastructure.Errors;
using QuestSystem.Api.Infrastructure.Localization;
using QuestSystem.Api.Services.Admin;
using QuestSystem.Api.Services.Game;
using Microsoft.Extensions.Configuration;

namespace QuestSystem.Tests;

/// <summary>Перевірка обчислень, графа та засобів адміністрування, які не потребують бази даних.</summary>
public class GameMathTests
{
    [Theory]
    [InlineData("  ДЕРЖПРОМ ", "Держпром", true)]
    [InlineData("пам’ятник   Шевченку.", "Пам'ятник Шевченку", true)]
    [InlineData("1929", "1928", false)]
    [InlineData("   ", "1928", false)]
    public void Answer_IsComparedAfterNormalization(string answer, string accepted, bool expected) =>
        Assert.Equal(expected, AnswerMatcher.IsAccepted(answer, [accepted]));

    [Fact]
    public void Statistics_AreCalculated()
    {
        double[] values = [2, 4, 4, 4, 5, 5, 7, 9];
        Assert.Equal(5, StationStatistics.Mean(values));
        Assert.Equal(4.5, StationStatistics.Median(values));
        Assert.Equal(2, StationStatistics.StandardDeviation(values));
        Assert.Equal(100, StationStatistics.DifficultyIndex(1, 1, 1, 1));
        Assert.Equal(0, StationStatistics.Ratio(1, 0));
    }

    [Fact]
    public void Graph_WithCycle_IsInvalid()
    {
        var (start, a, b, final) = (S(StationKind.Start), S(), S(), S(StationKind.Final));
        var report = GraphValidator.Validate([start, a, b, final], [T(start, a), T(a, b), T(b, a), T(start, final)]);
        Assert.Equal(new[] { a.Id, b.Id }.Order(), report.Errors.Select(e => e.StationId!.Value).Order());
    }

    [Fact]
    public void Graph_WithUnreachableScore_IsInvalid_AndRiskyScoreGivesWarning()
    {
        var (start, a, final) = (S(StationKind.Start), S(points: 100), S(StationKind.Final));
        Assert.Contains(GraphValidator.Validate([start, a, final], [T(start, a), T(a, final, 101)]).Errors,
            e => e.Code == "StationUnreachable" && e.StationId == final.Id);

        var risky = GraphValidator.Validate([start, a, final], [T(start, a), T(a, final, 100)]);
        Assert.Empty(risky.Errors);
        Assert.Contains(risky.Warnings, w => w.Code == "MinScoreMayBlock");
        Assert.Equal((100, 2), (risky.MaxScore, risky.StationsToFinish));
    }

    [Fact]
    public void Graph_WithoutFinal_IsInvalid() =>
        Assert.Equal("PublishRequiresStartAndFinal", GraphValidator.Validate([S(StationKind.Start)], []).Errors.Single().Code);

    [Fact]
    public void ModifiedBackup_IsRejected()
    {
        var files = new Dictionary<string, string> { ["Users.json"] = "[]" };
        var archive = BackupArchive.Write(DateTime.UtcNow, "v1", new() { ["Users"] = 0 }, files);
        Assert.Equal("[]", BackupArchive.Read(archive).Files["Users.json"]);

        Assert.Equal("BackupCorrupted", Assert.Throws<AppException>(() => BackupArchive.Read(archive[..^30])).MessageKey);
    }

    [Fact]
    public void Backup_CoversAllTablesOfTheModel()
    {
        using var db = TestSupport.CreateDb();
        var modelTables = db.Model.GetEntityTypes().Where(e => !e.IsOwned()).Select(e => Microsoft.EntityFrameworkCore.RelationalEntityTypeExtensions.GetTableName(e)!);
        Assert.Equal(modelTables.Distinct().Order(), BackupService.Tables.Order());
    }

    [Fact]
    public void Certificate_CanBeGeneratedActivatedAndProtectedFromDeletion()
    {
        var storage = TestSupport.TempStorage();
        var configuration = new ConfigurationBuilder()
            .AddInMemoryCollection([new("Certificates:StorePassword", "test-password")]).Build();
        var store = new CertificateStore(storage, new SettingsStore(storage), configuration);

        var created = store.Generate(new GenerateCertificateRequest("quest.local", 20));
        Assert.True(created.IsExpiringSoon);
        store.Activate(created.Thumbprint);

        Assert.Equal(created.Thumbprint, store.GetServerCertificate().Thumbprint);
        Assert.Equal("CertificateActive", Assert.Throws<AppException>(() => store.Delete(created.Thumbprint)).MessageKey);
        Assert.Equal("CertificateNotFound", Assert.Throws<AppException>(() => store.Activate("../x")).MessageKey);
    }

    [Theory]
    [InlineData("WrongAnswer")]
    [InlineData("CompletedLate")]
    [InlineData("TooManyAttempts")]
    [InlineData("StationUnreachable")]
    [InlineData("BackupSchemaMismatch")]
    public void Messages_ExistForNewCodes(string key) => Assert.True(Messages.Contains(key));

    private static Station S(StationKind kind = StationKind.Task, int points = 0) => new() { Kind = kind, Points = points };

    private static Transition T(Station from, Station to, int? minScore = null) => new()
    {
        FromStationId = from.Id, ToStationId = to.Id, MinScore = minScore,
        ConditionType = minScore is null ? TransitionCondition.Completed : TransitionCondition.MinScore
    };
}
