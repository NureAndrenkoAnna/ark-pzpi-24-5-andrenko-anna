using System.Text.Json;
using Microsoft.EntityFrameworkCore;
using QuestSystem.Api.Domain;
using QuestSystem.Api.Dtos;
using QuestSystem.Api.Infrastructure.Auth;
using QuestSystem.Api.Infrastructure.Errors;
using QuestSystem.Api.Infrastructure.Localization;
using QuestSystem.Api.Services;

namespace QuestSystem.Tests;

/// <summary>Перевірка сервісів серверної частини на базі даних у пам'яті.</summary>
public class ServiceTests
{
    // ---------- Автентифікація ----------

    [Fact]
    public async Task Register_ThenLogin_ReturnsTokenWithRoles()
    {
        await using var db = TestSupport.CreateDb();
        var auth = TestSupport.Auth(db);

        await auth.RegisterAsync(new RegisterRequest("Anna@Test.ua", "Password123", "Анна",
            [UserRole.Author], "en-GB", "Europe/Kyiv", UnitSystem.Imperial, AcceptPrivacyPolicy: true), default);
        var login = await auth.LoginAsync(new LoginRequest("anna@test.ua", "Password123"), default);

        Assert.False(string.IsNullOrEmpty(login.AccessToken));
        Assert.Equal("anna@test.ua", login.User.Email);
        Assert.Equal("en-GB", login.User.Language);
        Assert.Contains(UserRole.Author, login.User.Roles);
    }

    [Fact]
    public async Task Register_WithoutPrivacyConsent_IsRejected()
    {
        await using var db = TestSupport.CreateDb();
        var ex = await Assert.ThrowsAsync<AppException>(() => TestSupport.Auth(db).RegisterAsync(
            new RegisterRequest("a@test.ua", "Password123", "Анна", null, null, null, null, false), default));
        Assert.Equal("PrivacyConsentRequired", ex.MessageKey);
    }

    [Fact]
    public async Task Register_AdminRole_IsForbidden()
    {
        await using var db = TestSupport.CreateDb();
        var ex = await Assert.ThrowsAsync<AppException>(() => TestSupport.Auth(db).RegisterAsync(
            new RegisterRequest("a@test.ua", "Password123", "Анна", [UserRole.Admin], null, null, null, true), default));
        Assert.Equal(403, ex.StatusCode);
    }

    [Fact]
    public async Task Login_WrongPassword_ReturnsUnauthorized()
    {
        await using var db = TestSupport.CreateDb();
        var auth = TestSupport.Auth(db);
        await auth.RegisterAsync(new RegisterRequest("a@test.ua", "Password123", "Анна", null, null, null, null, true), default);

        var ex = await Assert.ThrowsAsync<AppException>(() => auth.LoginAsync(new LoginRequest("a@test.ua", "wrong-pass"), default));
        Assert.Equal(401, ex.StatusCode);
    }

    // ---------- Журнал подій ----------

    [Fact]
    public async Task CreateEvent_SameIdempotencyKey_IsStoredOnce()
    {
        await using var db = TestSupport.CreateDb();
        var f = await TestSupport.SeedRunningSessionAsync(db);
        var service = EventServiceFor(db, TestSupport.UserPrincipal(f.PlayerId, Roles.Player));
        var request = new CreateEventRequest("app:0f8fad5b-d9cb-469f-a165-70867728950e", EventType.CodeScanned,
            f.SessionId, f.TeamId, f.StartStationId, null, JsonDocument.Parse("""{"code":"KH-01"}""").RootElement, null);

        var first = await service.CreateAsync(request, default);
        var second = await service.CreateAsync(request, default);

        Assert.False(first.Duplicate);
        Assert.True(second.Duplicate);
        Assert.Equal(first.Event.Id, second.Event.Id);
        Assert.Equal(1, await db.Events.CountAsync());
    }

    [Fact]
    public async Task CreateEvent_SessionPaused_IsRejected()
    {
        await using var db = TestSupport.CreateDb();
        var f = await TestSupport.SeedRunningSessionAsync(db);
        var session = await db.Sessions.FirstAsync(s => s.Id == f.SessionId);
        session.Status = SessionStatus.Paused;
        await db.SaveChangesAsync();

        var service = EventServiceFor(db, TestSupport.UserPrincipal(f.PlayerId, Roles.Player));
        var ex = await Assert.ThrowsAsync<AppException>(() => service.CreateAsync(
            new CreateEventRequest("app:paused-event-1", EventType.CodeScanned, f.SessionId, f.TeamId, null, null, null, null),
            default));
        Assert.Equal("SessionNotRunning", ex.MessageKey);
    }

    [Fact]
    public async Task CreateEvent_StationFromAnotherVersion_IsRejected()
    {
        await using var db = TestSupport.CreateDb();
        var f = await TestSupport.SeedRunningSessionAsync(db);
        var foreign = new Station { ScenarioVersionId = Guid.NewGuid(), Title = new LocalizedText { Uk = "Чужа" } };
        db.Stations.Add(foreign);
        await db.SaveChangesAsync();

        var service = EventServiceFor(db, TestSupport.UserPrincipal(f.PlayerId, Roles.Player));
        var ex = await Assert.ThrowsAsync<AppException>(() => service.CreateAsync(
            new CreateEventRequest("app:foreign-station-1", EventType.CodeScanned, f.SessionId, f.TeamId, foreign.Id, null, null, null),
            default));
        Assert.Equal("StationNotInSession", ex.MessageKey);
    }

    [Fact]
    public async Task CreateEvent_PlayerNotInTeam_IsForbidden()
    {
        await using var db = TestSupport.CreateDb();
        var f = await TestSupport.SeedRunningSessionAsync(db);
        var stranger = TestSupport.UserPrincipal(Guid.NewGuid(), Roles.Player);

        var ex = await Assert.ThrowsAsync<AppException>(() => EventServiceFor(db, stranger).CreateAsync(
            new CreateEventRequest("app:stranger-event-1", EventType.CodeScanned, f.SessionId, f.TeamId, null, null, null, null),
            default));
        Assert.Equal("NotTeamMember", ex.MessageKey);
    }

    [Fact]
    public async Task CreateEvent_FromBoundDevice_TakesSessionAndStationFromBinding()
    {
        await using var db = TestSupport.CreateDb();
        var f = await TestSupport.SeedRunningSessionAsync(db);
        var device = new Device
        {
            Name = "ESP32", HardwareId = "wokwi-1", ApiKeyHash = KeyUtilities.HashKey("dk_test"),
            SessionId = f.SessionId, StationId = f.StartStationId, ActiveTeamId = f.TeamId
        };
        db.Devices.Add(device);
        await db.SaveChangesAsync();

        var service = EventServiceFor(db, TestSupport.DevicePrincipal(device.Id));
        var result = await service.CreateAsync(
            new CreateEventRequest("dev:wokwi-1:boot1:1", EventType.DeviceActionDetected, null, null, null, null, null, null),
            default);

        Assert.Equal(f.SessionId, result.Event.SessionId);
        Assert.Equal(f.StartStationId, result.Event.StationId);
        Assert.Equal(f.TeamId, result.Event.TeamId);
        Assert.Equal(device.Id, result.Event.DeviceId);
    }

    // ---------- Граф сценарію ----------

    [Fact]
    public async Task AddTransition_StationFromAnotherVersion_IsRejected()
    {
        await using var db = TestSupport.CreateDb();
        var authorId = Guid.NewGuid();
        var (graph, scenarios) = GraphServicesFor(db, TestSupport.UserPrincipal(authorId, Roles.Author));
        var created = await scenarios.CreateAsync(
            new CreateScenarioRequest(new LocalizedTextDto("Квест", "Quest"), null, "uk", null), default);
        var versionId = created.Versions[0].Id;

        var start = await graph.AddStationAsync(versionId, StationReq(StationKind.Start), default);
        var foreign = new Station { ScenarioVersionId = Guid.NewGuid(), Title = new LocalizedText { Uk = "Чужа" } };
        db.Stations.Add(foreign);
        await db.SaveChangesAsync();

        var ex = await Assert.ThrowsAsync<AppException>(() => graph.AddTransitionAsync(versionId,
            new TransitionRequest(start.Id, foreign.Id, TransitionCondition.Completed, null), default));
        Assert.Equal("StationNotInVersion", ex.MessageKey);
    }

    [Fact]
    public async Task PublishedVersion_CannotBeEdited_ButCanBeCopiedToNewDraft()
    {
        await using var db = TestSupport.CreateDb();
        var authorId = Guid.NewGuid();
        var author = TestSupport.UserPrincipal(authorId, Roles.Author, Roles.Organizer);
        var (graph, scenarios) = GraphServicesFor(db, author);
        var created = await scenarios.CreateAsync(
            new CreateScenarioRequest(new LocalizedTextDto("Квест", null), null, "uk", null), default);
        var versionId = created.Versions[0].Id;
        var start = await graph.AddStationAsync(versionId, StationReq(StationKind.Start), default);
        var final = await graph.AddStationAsync(versionId, StationReq(StationKind.Final), default);
        await graph.AddTransitionAsync(versionId, new TransitionRequest(start.Id, final.Id, TransitionCondition.Completed, null), default);

        await scenarios.PublishAsync(versionId, default);
        var ex = await Assert.ThrowsAsync<AppException>(() => graph.AddStationAsync(versionId, StationReq(StationKind.Task), default));
        Assert.Equal("VersionNotEditable", ex.MessageKey);

        var draft = await scenarios.CreateVersionAsync(created.Id, default);
        var copied = await graph.GetGraphAsync(draft.Id, default);
        Assert.Equal(2, draft.VersionNumber);
        Assert.Equal(2, copied.Stations.Count);
        Assert.Single(copied.Transitions);
        Assert.All(copied.Stations, s => Assert.Equal(draft.Id, s.ScenarioVersionId));
    }

    [Fact]
    public async Task AnswerStation_WithoutAcceptedAnswers_IsRejected()
    {
        await using var db = TestSupport.CreateDb();
        var (graph, scenarios) = GraphServicesFor(db, TestSupport.UserPrincipal(Guid.NewGuid(), Roles.Author));
        var created = await scenarios.CreateAsync(
            new CreateScenarioRequest(new LocalizedTextDto("Квест", null), null, "uk", null), default);

        var request = StationReq(StationKind.Task) with { TaskType = TaskType.Answer, AcceptedAnswers = [] };
        var ex = await Assert.ThrowsAsync<AppException>(() => graph.AddStationAsync(created.Versions[0].Id, request, default));
        Assert.Equal("AnswersRequired", ex.MessageKey);
    }

    // ---------- Допоміжні методи ----------

    private static EventService EventServiceFor(QuestSystem.Api.Data.QuestDbContext db, CurrentUser user) =>
        TestSupport.Services(db, user).Events;

    private static (GraphService Graph, ScenarioService Scenarios) GraphServicesFor(
        QuestSystem.Api.Data.QuestDbContext db, CurrentUser user)
    {
        var scenarios = new ScenarioService(db, user);
        return (new GraphService(db, scenarios), scenarios);
    }

    private static StationRequest StationReq(StationKind kind) => new(
        kind, ActivationType.None, TaskType.None, new LocalizedTextDto(kind.ToString(), null), null, null, null, null,
        Points: 10, TimeLimitSeconds: null, PositionX: 0, PositionY: 0);
}
