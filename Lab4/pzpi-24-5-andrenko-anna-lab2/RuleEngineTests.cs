using System.Text.Json;
using Microsoft.EntityFrameworkCore;
using QuestSystem.Api.Data;
using QuestSystem.Api.Domain;
using QuestSystem.Api.Dtos;
using QuestSystem.Api.Infrastructure.Auth;
using QuestSystem.Api.Infrastructure.Errors;
using QuestSystem.Api.Services.Game;

namespace QuestSystem.Tests;

/// <summary>
/// Перевірка рушія правил на графі з рисунка 1 Vision and Scope:
/// Старт → QR → (запитання, QR) → IoT-станція → Фінал.
/// </summary>
public class RuleEngineTests
{
    private int _eventNumber;

    [Fact]
    public async Task SessionStart_CompletesEmptyStart_AndOpensFirstStation()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        var state = await PlayerServices(db, g).Teams.GetStateAsync(g.TeamId, default);

        Assert.Equal([g.Start, g.First], state.Stations.Select(s => s.StationId));
        Assert.Null(state.Stations[1].Content); // текст завдання прихований до активації
    }

    [Fact]
    public async Task JoinStation_OpensOnlyAfterAllIncomingStations()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        var fork = await ScanAsync(db, g, g.First, "QR-1");
        Assert.Equal(new[] { g.Question, g.Second }.Order(), fork.OpenedStations.Order());

        Assert.Empty((await AnswerAsync(db, g, "1928")).OpenedStations);
        Assert.Equal([g.Box], (await ScanAsync(db, g, g.Second, "QR-2")).OpenedStations);
    }

    [Fact]
    public async Task FullRoute_AwardsPoints_AndFinishesTeamAndSession()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        await ReachBoxAsync(db, g);
        Assert.Equal(EventResult.Accepted, (await SendAsync(db, g, EventType.DeviceTaskStarted, g.Box, null)).Event.Result);

        var wrong = await DeviceAsync(db, g, "press,open");
        var right = await DeviceAsync(db, g, "OPEN, press");

        Assert.Equal("WrongSequence", wrong.Event.Reason);
        Assert.Equal(EventResult.Accepted, right.Event.Result);
        Assert.Equal(10 + 100 + 20 + 50, right.TeamScore);
        Assert.NotNull((await db.Teams.AsNoTracking().FirstAsync()).FinishedAtUtc);
        Assert.Equal(SessionStatus.Finished, (await db.Sessions.AsNoTracking().FirstAsync()).Status);
    }

    [Fact]
    public async Task LockedStation_WrongCode_AndRepeatedCompletion_AreRejectedWithoutPoints()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        Assert.Equal("StationLocked", (await AnswerAsync(db, g, "1928")).Event.Reason);
        Assert.Equal("WrongCode", (await ScanAsync(db, g, g.First, "QR-9")).Event.Reason);
        Assert.Equal(10, (await ScanAsync(db, g, g.First, "QR-1")).Event.PointsDelta);

        var repeated = await ScanAsync(db, g, g.First, "QR-1");
        Assert.Equal("StationAlreadyCompleted", repeated.Event.Reason);
        Assert.Equal(10, repeated.TeamScore);
    }

    [Fact]
    public async Task Hints_AreIssuedInOrder_AndReduceAwardOnce()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        await ScanAsync(db, g, g.First, "QR-1");

        Assert.Equal("HintOutOfOrder", (await SendAsync(db, g, EventType.HintRequested, g.Question, null, g.SecondHint)).Event.Reason);
        var hint = await SendAsync(db, g, EventType.HintRequested, g.Question, null);
        await SendAsync(db, g, EventType.HintRequested, g.Question, null, hint.Hint!.Id); // повторний перегляд

        Assert.Equal(1, hint.Hint.OrderIndex);
        Assert.Equal(80, (await AnswerAsync(db, g, " 1928 ")).Event.PointsDelta);
    }

    [Fact]
    public async Task LateAnswer_GetsConfiguredShareOfPoints()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        await ScanAsync(db, g, g.First, "QR-1");
        (await db.TeamProgress.FirstAsync(p => p.StationId == g.Question)).StartedAtUtc = DateTime.UtcNow.AddMinutes(-11);
        await db.SaveChangesAsync();

        var result = await AnswerAsync(db, g, "1928", new SystemSettings { LateCompletionPercent = 25 });
        Assert.Equal("CompletedLate", result.Event.Reason);
        Assert.Equal(25, result.Event.PointsDelta);
    }

    [Fact]
    public async Task TooManyWrongAttempts_AreBlocked()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        await ScanAsync(db, g, g.First, "QR-1");
        var settings = new SystemSettings { MaxWrongAttemptsPerMinute = 2 };
        await AnswerAsync(db, g, "1900", settings);
        await AnswerAsync(db, g, "1901", settings);
        Assert.Equal("TooManyAttempts", (await AnswerAsync(db, g, "1928", settings)).Event.Reason);
    }

    [Fact]
    public async Task DeviceAction_WithoutTeam_IsRejected()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        Assert.Equal("NoActiveTeam", (await DeviceAsync(db, g, "open,press")).Event.Reason);
    }

    [Fact]
    public async Task Resume_ShiftsDeadlineByPauseDuration()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        var before = (await db.Sessions.AsNoTracking().FirstAsync()).EndsAtUtc!.Value;
        var sessions = OrganizerServices(db, g).Sessions;

        await sessions.ChangeStatusAsync(g.SessionId, SessionStatus.Paused, default);
        (await db.Events.OrderBy(e => e.Id).LastAsync()).ReceivedAtUtc = DateTime.UtcNow.AddMinutes(-10);
        await db.SaveChangesAsync();
        await sessions.ChangeStatusAsync(g.SessionId, SessionStatus.Running, default);

        var after = (await db.Sessions.AsNoTracking().FirstAsync()).EndsAtUtc!.Value;
        Assert.InRange((after - before).TotalMinutes, 9.9, 10.1);
    }

    [Fact]
    public async Task ExpiredSession_RejectsEvents_AndIsFinishedByWorker()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        (await db.Sessions.FirstAsync()).EndsAtUtc = DateTime.UtcNow.AddSeconds(-1);
        await db.SaveChangesAsync();

        var ex = await Assert.ThrowsAsync<AppException>(() => ScanAsync(db, g, g.First, "QR-1"));
        Assert.Equal("SessionTimeExpired", ex.MessageKey);
        await OrganizerServices(db, g).Sessions.FinishExpiredAsync(default);
        Assert.Equal(SessionStatus.Finished, (await db.Sessions.AsNoTracking().FirstAsync()).Status);
    }

    [Fact]
    public async Task ManualAdjustment_IsLoggedWithOldAndNewValue()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        var teams = OrganizerServices(db, g).Teams;
        var log = await teams.AdjustScoreAsync(g.TeamId, new AdjustScoreRequest(15, "Збій QR-коду"), default);

        Assert.Equal((0, 15), (log.Payload!.Value.GetProperty("from").GetInt32(), log.Payload.Value.GetProperty("to").GetInt32()));
        Assert.Equal("Збій QR-коду", log.Reason);
        var ex = await Assert.ThrowsAsync<AppException>(() => teams.AdjustScoreAsync(g.TeamId, new AdjustScoreRequest(-16, "Штраф"), default));
        Assert.Equal("ScoreBelowZero", ex.MessageKey);
    }

    [Fact]
    public async Task AnotherPlayersEventKey_IsNotDisclosed()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        var saved = await ScanAsync(db, g, g.First, "QR-1");
        var stranger = TestSupport.Services(db, TestSupport.UserPrincipal(Guid.NewGuid(), Roles.Player)).Events;
        var ex = await Assert.ThrowsAsync<AppException>(() => stranger.CreateAsync(
            new CreateEventRequest(saved.Event.IdempotencyKey, EventType.CodeScanned, g.SessionId, g.TeamId, g.First, null, null, null), default));
        Assert.Equal("IdempotencyKeyTaken", ex.MessageKey);
    }

    [Fact]
    public async Task Analytics_CountsErrorsAndHints()
    {
        await using var db = TestSupport.CreateDb();
        var g = await SeedAsync(db);
        await ScanAsync(db, g, g.First, "QR-1");
        await AnswerAsync(db, g, "1900");
        await SendAsync(db, g, EventType.HintRequested, g.Question, null);
        await AnswerAsync(db, g, "1928");

        var report = await OrganizerServices(db, g).Analytics.GetAsync(g.SessionId, default);
        var question = report.Stations.Single(s => s.StationId == g.Question);
        Assert.Equal((2, 0.5, 1.0), (question.Attempts, question.ErrorRate, question.AverageHints));
        Assert.Equal(g.Question, report.Stations[0].StationId); // найскладніша станція – перша
        Assert.Equal(0.667, report.Teams.Single().Accuracy);
    }

    // ---------- Підготовка даних ----------

    private record Quest(Guid OrganizerId, Guid PlayerId, Guid SessionId, Guid TeamId, Guid DeviceId, Guid Start, Guid First,
        Guid Question, Guid Second, Guid Box, Guid SecondHint);

    private static async Task<Quest> SeedAsync(QuestDbContext db)
    {
        var organizer = new User { Email = "org@test", DisplayName = "Org" };
        var player = new User { Email = "player@test", DisplayName = "Player" };
        var scenario = new Scenario { AuthorId = organizer.Id };
        var version = new ScenarioVersion
        {
            ScenarioId = scenario.Id, VersionNumber = 1, Status = VersionStatus.Published, TimeLimitMinutes = 60,
            Title = new LocalizedText { Uk = "Квест" }
        };
        var start = NewStation(StationKind.Start, 0);
        var first = NewStation(StationKind.Task, 10, ActivationType.QrCode, code: "QR-1");
        var question = NewStation(StationKind.Task, 100, task: TaskType.Answer);
        question.AcceptedAnswers = ["1928"];
        question.TimeLimitSeconds = 600;
        question.Hints = [NewHint(1, 20), NewHint(2, 30)];
        var second = NewStation(StationKind.Task, 20, ActivationType.QrCode, code: "QR-2");
        var box = NewStation(StationKind.Task, 50, task: TaskType.DeviceAction);
        box.DeviceActionSequence = "open,press";
        var final = NewStation(StationKind.Final, 0);
        version.Stations.AddRange([start, first, question, second, box, final]);
        foreach (var (from, to) in new[] { (start, first), (first, question), (first, second), (question, box), (second, box), (box, final) })
            version.Transitions.Add(new Transition { ScenarioVersionId = version.Id, FromStationId = from.Id, ToStationId = to.Id });

        var session = new Session { ScenarioVersionId = version.Id, OrganizerId = organizer.Id, Name = "Test", JoinCode = "ABC123" };
        var team = new Team { SessionId = session.Id, Name = "Команда" };
        team.Members.Add(new TeamMember { TeamId = team.Id, UserId = player.Id });
        var device = new Device { Name = "ESP32", HardwareId = "wokwi-1", ApiKeyHash = "x", SessionId = session.Id, StationId = box.Id };
        db.AddRange(organizer, player, scenario, version, session, team, device);
        await db.SaveChangesAsync();

        var quest = new Quest(organizer.Id, player.Id, session.Id, team.Id, device.Id, start.Id, first.Id, question.Id, second.Id,
            box.Id, question.Hints[1].Id);
        await OrganizerServices(db, quest).Sessions.ChangeStatusAsync(session.Id, SessionStatus.Running, default);
        return quest;

        Station NewStation(StationKind kind, int points, ActivationType activation = ActivationType.None,
            TaskType task = TaskType.None, string? code = null) => new()
        {
            ScenarioVersionId = version.Id, Kind = kind, Points = points, ActivationType = activation, TaskType = task,
            ActivationCode = code, Title = new LocalizedText { Uk = kind.ToString() }, Content = new LocalizedText { Uk = "Текст" }
        };
        static Hint NewHint(int order, int penalty) => new()
        {
            OrderIndex = order, PenaltyPoints = penalty, Text = new LocalizedText { Uk = $"Підказка {order}" }
        };
    }

    private static ServiceSet OrganizerServices(QuestDbContext db, Quest g) =>
        TestSupport.Services(db, TestSupport.UserPrincipal(g.OrganizerId, Roles.Organizer));

    private static ServiceSet PlayerServices(QuestDbContext db, Quest g, SystemSettings? settings = null) =>
        TestSupport.Services(db, TestSupport.UserPrincipal(g.PlayerId, Roles.Player), settings);

    private async Task ReachBoxAsync(QuestDbContext db, Quest g)
    {
        await ScanAsync(db, g, g.First, "QR-1");
        await AnswerAsync(db, g, "1928");
        await ScanAsync(db, g, g.Second, "QR-2");
    }

    private Task<EventWriteResult> ScanAsync(QuestDbContext db, Quest g, Guid station, string code) =>
        SendAsync(db, g, EventType.CodeScanned, station, new { code });

    private Task<EventWriteResult> AnswerAsync(QuestDbContext db, Quest g, string answer, SystemSettings? settings = null) =>
        SendAsync(db, g, EventType.AnswerSubmitted, g.Question, new { answer }, settings: settings);

    private Task<EventWriteResult> SendAsync(QuestDbContext db, Quest g, EventType type, Guid station, object? payload,
        Guid? hintId = null, SystemSettings? settings = null) =>
        PlayerServices(db, g, settings).Events.CreateAsync(new CreateEventRequest($"app:test-{++_eventNumber:D4}", type, g.SessionId,
            g.TeamId, station, hintId, ToJson(payload), null), default);

    private Task<EventWriteResult> DeviceAsync(QuestDbContext db, Quest g, string sequence) =>
        TestSupport.Services(db, TestSupport.DevicePrincipal(g.DeviceId)).Events.CreateAsync(new CreateEventRequest(
            $"dev:test-{++_eventNumber:D4}", EventType.DeviceActionDetected, null, null, null, null, ToJson(new { sequence }), null), default);

    private static JsonElement? ToJson(object? value) => value is null ? null : JsonSerializer.SerializeToElement(value);
}
