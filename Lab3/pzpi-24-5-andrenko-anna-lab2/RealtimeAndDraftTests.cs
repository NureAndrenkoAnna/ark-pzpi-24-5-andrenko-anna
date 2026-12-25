using System.Net;
using System.Text;
using Microsoft.EntityFrameworkCore;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using QuestSystem.Api.Data;
using QuestSystem.Api.Domain;
using QuestSystem.Api.Dtos;
using QuestSystem.Api.Infrastructure.Auth;
using QuestSystem.Api.Infrastructure.Errors;
using QuestSystem.Api.Services;
using QuestSystem.Api.Services.Llm;

namespace QuestSystem.Tests;

/// <summary>Сповіщення реального часу та чернетки мовної моделі.</summary>
public class RealtimeAndDraftTests
{
    [Fact]
    public async Task NewEvent_NotifiesSubscribersOnce_AndDuplicateDoesNot()
    {
        await using var db = TestSupport.CreateDb();
        var f = await TestSupport.SeedRunningSessionAsync(db);
        var notifier = new RecordingNotifier();
        var events = TestSupport.Services(db, TestSupport.UserPrincipal(f.PlayerId, Roles.Player), notifier: notifier).Events;
        var request = new CreateEventRequest("app:notify-0001", EventType.HintRequested, f.SessionId, f.TeamId, f.StartStationId, null, null, null);

        await events.CreateAsync(request, default);
        await events.CreateAsync(request, default);
        Assert.Equal([f.SessionId], notifier.Sessions);
    }

    [Theory]
    [InlineData("Його заснував Каразін.", true)]
    [InlineData("Згадайте Каразіна та його справу", true)]
    [InlineData("Це був 1928-й рік", true)]
    [InlineData("Скануйте KH-01 біля входу", true)]
    [InlineData("Університет носить його ім'я.", false)]
    [InlineData("Це сталося у 1920-х роках", false)]
    public void HintSafety_DetectsAnswer(string text, bool expected) =>
        Assert.Equal(expected, HintSafety.RevealsAnswer(text, new Station { AcceptedAnswers = ["Каразін", "1928"], ActivationCode = "KH-01" }));

    [Fact]
    public async Task HintDraft_ChangesScenarioOnlyAfterApproval()
    {
        await using var db = TestSupport.CreateDb();
        var (service, version, station) = await SeedAsync(db, Author(), "Подумайте про 1920-ті роки.");
        var draft = await service.GenerateAsync(version, new GenerateDraftRequest(DraftKind.Hint, station, null, null), default);
        Assert.Equal(DraftStatus.Pending, draft.Status);
        Assert.Empty(db.Hints);

        var approved = await service.ApproveAsync(draft.Id, new ApproveDraftRequest(null, 15), default);
        var hint = Assert.Single(db.Hints);
        Assert.Equal(DraftStatus.Approved, approved.Status);
        Assert.Equal((1, 15, "Подумайте про 1920-ті роки."), (hint.OrderIndex, hint.PenaltyPoints, hint.Text.Uk));

        var ex = await Assert.ThrowsAsync<AppException>(() => service.RejectAsync(draft.Id, default));
        Assert.Equal("DraftAlreadyReviewed", ex.MessageKey);
    }

    [Fact]
    public async Task DraftWithAnswer_IsMarked_AndNeedsEditingBeforeApproval()
    {
        await using var db = TestSupport.CreateDb();
        var (service, version, station) = await SeedAsync(db, Author(), "Правильна відповідь – 1928.");
        var draft = await service.GenerateAsync(version, new GenerateDraftRequest(DraftKind.Hint, station, "uk", null), default);
        Assert.True(draft.RevealsAnswer);

        var ex = await Assert.ThrowsAsync<AppException>(() => service.ApproveAsync(draft.Id, new ApproveDraftRequest(null, null), default));
        Assert.Equal("DraftRevealsAnswer", ex.MessageKey);
        await service.ApproveAsync(draft.Id, new ApproveDraftRequest("Кінець 1920-х років.", null), default);
        Assert.Equal("Кінець 1920-х років.", Assert.Single(db.Hints).Text.Uk);
    }

    [Fact]
    public async Task StoryDraft_ReplacesDescription_AndRejectedDraftDoesNot()
    {
        await using var db = TestSupport.CreateDb();
        var (service, version, _) = await SeedAsync(db, Author(), "Новий сюжет");
        var rejected = await service.GenerateAsync(version, new GenerateDraftRequest(DraftKind.Story, null, null, null), default);
        await service.RejectAsync(rejected.Id, default);
        Assert.Null((await db.ScenarioVersions.AsNoTracking().FirstAsync()).Description);

        var draft = await service.GenerateAsync(version, new GenerateDraftRequest(DraftKind.Story, null, null, null), default);
        await service.ApproveAsync(draft.Id, new ApproveDraftRequest(null, null), default);
        Assert.Equal("Новий сюжет", (await db.ScenarioVersions.AsNoTracking().FirstAsync()).Description!.Uk);
    }

    [Fact]
    public async Task GeminiClient_SendsKeyInHeader_AndSkipsThoughts()
    {
        var handler = new StubHandler(HttpStatusCode.OK,
            """{"candidates":[{"content":{"parts":[{"text":"міркування","thought":true},{"text":" Готовий "},{"text":"текст\n"}]}}]}""");
        Assert.Equal("Готовий текст", await Client(handler).GenerateAsync("інструкція", "запит", default));

        Assert.Equal("test-key", handler.Request!.Headers.GetValues("x-goog-api-key").Single());
        Assert.Equal("/v1beta/models/test-model:generateContent", handler.Request.RequestUri!.PathAndQuery);
    }

    [Theory]
    [InlineData(HttpStatusCode.TooManyRequests, "{}", "LlmLimitReached")]
    [InlineData(HttpStatusCode.Forbidden, "{}", "LlmRejected")]
    [InlineData(HttpStatusCode.InternalServerError, "{}", "LlmUnavailable")]
    [InlineData(HttpStatusCode.OK, """{"promptFeedback":{"blockReason":"SAFETY"}}""", "LlmEmptyResponse")]
    public async Task GeminiClient_ReportsFailures(HttpStatusCode status, string body, string expected)
    {
        var ex = await Assert.ThrowsAsync<AppException>(() => Client(new StubHandler(status, body)).GenerateAsync("i", "p", default));
        Assert.Equal(expected, ex.MessageKey);
    }

    [Fact]
    public async Task GeminiClient_WithoutKey_IsNotCalled()
    {
        var handler = new StubHandler(HttpStatusCode.OK, "{}");
        var ex = await Assert.ThrowsAsync<AppException>(() => Client(handler, key: "").GenerateAsync("i", "p", default));
        Assert.Equal("LlmNotConfigured", ex.MessageKey);
        Assert.Null(handler.Request);
    }

    // ---------- Допоміжні засоби ----------

    private static CurrentUser Author() => TestSupport.UserPrincipal(Guid.NewGuid(), Roles.Author);

    private static async Task<(DraftService Service, Guid VersionId, Guid StationId)> SeedAsync(QuestDbContext db, CurrentUser author,
        string llmText)
    {
        var scenarios = new ScenarioService(db, author);
        var created = await scenarios.CreateAsync(new CreateScenarioRequest(new LocalizedTextDto("Квест", null), null, "uk", null), default);
        var versionId = created.Versions[0].Id;
        var station = new Station
        {
            ScenarioVersionId = versionId, TaskType = TaskType.Answer, AcceptedAnswers = ["1928"], Title = new LocalizedText { Uk = "Держпром" }
        };
        db.Stations.Add(station);
        await db.SaveChangesAsync();
        return (new DraftService(db, author, scenarios, new FakeLlm(llmText)), versionId, station.Id);
    }

    private static GeminiClient Client(StubHandler handler, string key = "test-key") => new(
        new HttpClient(handler) { BaseAddress = new Uri("https://gemini.test/") },
        Options.Create(new GeminiOptions { ApiKey = key, Model = "test-model" }), NullLogger<GeminiClient>.Instance);

    private class FakeLlm(string text) : ILlmClient
    {
        public Task<string> GenerateAsync(string instruction, string prompt, CancellationToken ct) => Task.FromResult(text);
    }

    private class StubHandler(HttpStatusCode status, string body) : HttpMessageHandler
    {
        public HttpRequestMessage? Request { get; private set; }

        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct)
        {
            Request = request;
            return Task.FromResult(new HttpResponseMessage(status) { Content = new StringContent(body, Encoding.UTF8, "application/json") });
        }
    }
}
