using System.Globalization;
using System.Security.Claims;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Identity;
using Microsoft.EntityFrameworkCore;
using Microsoft.EntityFrameworkCore.Diagnostics;
using Microsoft.Extensions.Options;
using QuestSystem.Api.Data;
using QuestSystem.Api.Domain;
using QuestSystem.Api.Dtos;
using QuestSystem.Api.Infrastructure.Auth;
using QuestSystem.Api.Infrastructure.Localization;
using QuestSystem.Api.Realtime;
using QuestSystem.Api.Services;
using QuestSystem.Api.Services.Admin;
using QuestSystem.Api.Services.Game;

namespace QuestSystem.Tests;

/// <summary>Допоміжні засоби тестів: БД у пам'яті, підставний користувач, тестові дані.</summary>
internal static class TestSupport
{
    public static QuestDbContext CreateDb() =>
        new(new DbContextOptionsBuilder<QuestDbContext>()
            .UseInMemoryDatabase(Guid.NewGuid().ToString())
            .ConfigureWarnings(w => w.Ignore(InMemoryEventId.TransactionIgnoredWarning))
            .Options);

    public static CurrentUser UserPrincipal(Guid userId, params string[] roles)
    {
        var claims = new List<Claim> { new(AuthConstants.ClaimUserId, userId.ToString()) };
        claims.AddRange(roles.Select(r => new Claim(AuthConstants.ClaimRole, r)));
        return Principal(claims);
    }

    public static CurrentUser DevicePrincipal(Guid deviceId) => Principal(
    [
        new Claim(AuthConstants.ClaimDeviceId, deviceId.ToString()),
        new Claim(AuthConstants.ClaimRole, Roles.Device)
    ]);

    public static TokenService Tokens() => new(Options.Create(new JwtOptions
    {
        Issuer = "test",
        Audience = "test",
        SigningKey = "test-signing-key-0123456789-abcdefghijklmnop",
        LifetimeMinutes = 60
    }));

    public static AuthService Auth(QuestDbContext db) => new(db, new PasswordHasher<User>(), Tokens());

    public static StorageOptions TempStorage() => new(Path.Combine(Path.GetTempPath(), "quest-tests", Guid.NewGuid().ToString("N")));

    public static ServiceSet Services(QuestDbContext db, CurrentUser user, SystemSettings? system = null,
        ISessionNotifier? notifier = null)
    {
        var settings = new SettingsStore(TempStorage());
        if (system is not null) settings.Update(system);
        notifier ??= new RecordingNotifier();
        var loader = new QuestRunLoader(db, settings);
        var sessions = new SessionService(db, user, new LocaleFormatter(), loader, notifier);
        return new ServiceSet(sessions, new EventService(db, user, sessions, loader, settings, notifier),
            new TeamService(db, user, sessions, loader, notifier), new AnalyticsService(db, sessions, loader));
    }

    /// <summary>Виконує дію з указаною культурою запиту.</summary>
    public static void WithCulture(string culture, Action action)
    {
        var (prev, prevUi) = (CultureInfo.CurrentCulture, CultureInfo.CurrentUICulture);
        CultureInfo.CurrentCulture = CultureInfo.CurrentUICulture = new CultureInfo(culture);
        try { action(); }
        finally { (CultureInfo.CurrentCulture, CultureInfo.CurrentUICulture) = (prev, prevUi); }
    }

    /// <summary>
    /// Опублікована версія зі стартом і фіналом, запущена сесія, команда з одним гравцем.
    /// </summary>
    public static async Task<QuestFixture> SeedRunningSessionAsync(QuestDbContext db)
    {
        var organizer = new User { Email = "org@test", DisplayName = "Org", PasswordHash = "x" };
        var player = new User { Email = "player@test", DisplayName = "Player", PasswordHash = "x" };
        var scenario = new Scenario { AuthorId = organizer.Id };
        var version = new ScenarioVersion
        {
            ScenarioId = scenario.Id,
            VersionNumber = 1,
            Status = VersionStatus.Published,
            Title = new LocalizedText { Uk = "Сім чудес Харкова", En = "Seven Wonders of Kharkiv" }
        };
        var start = new Station { ScenarioVersionId = version.Id, Kind = StationKind.Start, Title = new LocalizedText { Uk = "Старт" } };
        var final = new Station { ScenarioVersionId = version.Id, Kind = StationKind.Final, Title = new LocalizedText { Uk = "Фінал" } };
        var session = new Session
        {
            ScenarioVersionId = version.Id,
            OrganizerId = organizer.Id,
            Name = "Test",
            JoinCode = "ABC123",
            Status = SessionStatus.Running
        };
        var team = new Team { SessionId = session.Id, Name = "Team A" };
        team.Members.Add(new TeamMember { TeamId = team.Id, UserId = player.Id });

        db.AddRange(organizer, player, scenario, version, start, final, session, team);
        await db.SaveChangesAsync();
        db.ChangeTracker.Clear();
        return new QuestFixture(organizer.Id, player.Id, version.Id, start.Id, final.Id, session.Id, team.Id);
    }

    private static CurrentUser Principal(IEnumerable<Claim> claims)
    {
        var identity = new ClaimsIdentity(claims, "Test", AuthConstants.ClaimName, AuthConstants.ClaimRole);
        var accessor = new HttpContextAccessor { HttpContext = new DefaultHttpContext { User = new ClaimsPrincipal(identity) } };
        return new CurrentUser(accessor);
    }
}

/// <summary>Запам'ятовує сповіщення замість надсилання через SignalR.</summary>
internal class RecordingNotifier : ISessionNotifier
{
    public List<Guid> Sessions { get; } = [];

    public Task SessionChangedAsync(Guid sessionId)
    {
        Sessions.Add(sessionId);
        return Task.CompletedTask;
    }
}

internal record ServiceSet(SessionService Sessions, EventService Events, TeamService Teams, AnalyticsService Analytics);

internal record QuestFixture(
    Guid OrganizerId,
    Guid PlayerId,
    Guid VersionId,
    Guid StartStationId,
    Guid FinalStationId,
    Guid SessionId,
    Guid TeamId);
