using System.Text.Json.Nodes;
using ECS3DLauncher.Services;
using Xunit;

namespace ECS3DManagedTests;

public class LauncherUpdateSettingsTests
{
  private readonly LauncherRig _rig = new();

  private LauncherSettingsStore NewStore() =>
    new(_rig.Files, _rig.Log, ShellFixtures.UserData, () => "/docs");

  private JsonObject Updates() => (JsonObject)_rig.Saved()!["updates"]!;

  [Fact]
  public void DefaultsAreNightlyCheckingAndNothingSkipped()
  {
    var settings = NewStore().Load();

    Assert.Equal(UpdateChannel.Nightly, settings.UpdateChannel);
    Assert.True(settings.CheckForUpdates);
    Assert.Null(settings.SkippedUpdate);
    Assert.Empty(_rig.Log.Warnings);
  }

  [Fact]
  public void EveryUpdateFieldSurvivesASaveAndLoad()
  {
    var store = NewStore();
    Assert.True(store.Save(store.Defaults() with { CheckForUpdates = false, SkippedUpdate = "nightly-20261219.26" }));

    var loaded = NewStore().Load();

    Assert.False(loaded.CheckForUpdates);
    Assert.Equal("nightly-20261219.26", loaded.SkippedUpdate);
    Assert.Equal(UpdateChannel.Nightly, loaded.UpdateChannel);
    Assert.Equal("nightly", (string)Updates()["channel"]!);
    Assert.Empty(_rig.Log.Warnings);
  }

  [Fact]
  public void UnknownFieldsInsideUpdatesSurviveASave()
  {
    _rig.Files.Seed(_rig.SettingsPath, """{ "updates": { "channel": "nightly", "lastCheck": "yesterday" } }""");
    var store = NewStore();
    var loaded = store.Load();

    Assert.True(store.Save(loaded with { SkippedUpdate = "nightly-20261219.26" }));

    Assert.Equal("yesterday", (string)Updates()["lastCheck"]!);
    Assert.Equal("nightly-20261219.26", (string)Updates()["skippedTag"]!);
  }

  [Fact]
  public void ASkippedTagOfNullRemovesTheKey()
  {
    var store = NewStore();
    Assert.True(store.Save(store.Defaults() with { SkippedUpdate = "nightly-20261219.26" }));
    Assert.True(Updates().ContainsKey("skippedTag"));

    Assert.True(store.Save(store.Defaults()));

    Assert.False(Updates().ContainsKey("skippedTag"));
  }

  [Theory]
  [InlineData("""{ "updates": "nightly" }""", "'updates'")]
  [InlineData("""{ "updates": { "channel": 3 } }""", "'updates.channel'")]
  [InlineData("""{ "updates": { "checkAutomatically": "yes" } }""", "'updates.checkAutomatically'")]
  [InlineData("""{ "updates": { "skippedTag": 7 } }""", "'updates.skippedTag'")]
  public void AFieldOfTheWrongTypeTakesItsDefaultWithOneWarning(string json, string field)
  {
    _rig.Files.Seed(_rig.SettingsPath, json);

    var settings = NewStore().Load();

    Assert.Equal(NewStore().Defaults().UpdateChannel, settings.UpdateChannel);
    Assert.True(settings.CheckForUpdates);
    Assert.Null(settings.SkippedUpdate);
    Assert.Contains(field, Assert.Single(_rig.Log.Warnings));
  }

  [Fact]
  public void AGoodFieldKeepsItsValueBesideABadOne()
  {
    _rig.Files.Seed(_rig.SettingsPath, """{ "updates": { "channel": 3, "checkAutomatically": false } }""");

    var settings = NewStore().Load();

    Assert.False(settings.CheckForUpdates);
    Assert.Single(_rig.Log.Warnings);
  }

  [Theory]
  [InlineData("beta")]
  [InlineData("stable")]
  [InlineData("Nightly")]
  public void AnUnknownOrUnavailableChannelTakesTheDefaultWithOneWarning(string key)
  {
    _rig.Files.Seed(_rig.SettingsPath, $$"""{ "updates": { "channel": "{{key}}", "checkAutomatically": false } }""");

    var settings = NewStore().Load();

    Assert.Equal(UpdateChannel.Nightly, settings.UpdateChannel);
    Assert.False(settings.CheckForUpdates);
    Assert.Contains("'updates.channel'", Assert.Single(_rig.Log.Warnings));
  }

  [Theory]
  [InlineData("\"beta\"")]
  [InlineData("\"stable\"")]
  [InlineData("3")]
  public void AnUnusableChannelIsWrittenBackAsReadUntilTheUserPicksOne(string raw)
  {
    _rig.Files.Seed(_rig.SettingsPath, $$"""{ "updates": { "channel": {{raw}}, "checkAutomatically": false } }""");
    var editor = _rig.NewEditor();

    var skipped = editor.SetSkippedUpdate("nightly-20261219.26");

    Assert.Equal(UpdateChannel.Nightly, editor.Current.UpdateChannel);
    Assert.True(skipped.Saved);
    Assert.Equal(raw, Updates()["channel"]!.ToJsonString());

    var picked = editor.SetUpdateChannel(UpdateChannel.Nightly);

    Assert.True(picked.Saved);
    Assert.Equal("nightly", (string)Updates()["channel"]!);
    Assert.Equal(SettingsUpdate.None, editor.SetUpdateChannel(UpdateChannel.Nightly));
  }
  [Fact]
  public void TheAvailableChannelKeyLoadsWithoutAWarning()
  {
    _rig.Files.Seed(_rig.SettingsPath, """{ "updates": { "channel": "nightly" } }""");

    Assert.Equal(UpdateChannel.Nightly, NewStore().Load().UpdateChannel);
    Assert.Empty(_rig.Log.Warnings);
  }

  [Fact]
  public void AnExplicitNullSkippedTagIsValidAndSilent()
  {
    _rig.Files.Seed(_rig.SettingsPath, """{ "updates": { "skippedTag": null } }""");

    Assert.Null(NewStore().Load().SkippedUpdate);
    Assert.Empty(_rig.Log.Warnings);
  }

  [Fact]
  public void TheEditorSavesEachUpdateSetting()
  {
    var editor = _rig.NewEditor();

    var skipped = editor.SetSkippedUpdate("nightly-20261219.26");
    var checking = editor.SetCheckForUpdates(false);

    Assert.True(skipped.Saved);
    Assert.True(checking.Saved);
    Assert.Equal("nightly-20261219.26", editor.Current.SkippedUpdate);
    Assert.False(editor.Current.CheckForUpdates);
    Assert.False((bool)Updates()["checkAutomatically"]!);
    Assert.Equal("nightly-20261219.26", (string)Updates()["skippedTag"]!);
  }

  [Fact]
  public void TheEditorIgnoresAnUnchangedValueAndClearsASkippedTag()
  {
    var editor = _rig.NewEditor();

    Assert.Equal(SettingsUpdate.None, editor.SetCheckForUpdates(true));
    Assert.Equal(SettingsUpdate.None, editor.SetUpdateChannel(UpdateChannel.Nightly));
    Assert.Equal(SettingsUpdate.None, editor.SetSkippedUpdate(null));
    Assert.True(editor.SetSkippedUpdate("t").Saved);
    Assert.True(editor.SetSkippedUpdate("").Saved);
    Assert.Null(editor.Current.SkippedUpdate);
    Assert.False(Updates().ContainsKey("skippedTag"));
  }

  [Fact]
  public void TheEditorSavesAChannelChange()
  {
    var editor = _rig.NewEditor();

    var update = editor.SetUpdateChannel(UpdateChannel.Stable);

    Assert.True(update.Saved);
    Assert.Equal(UpdateChannel.Stable, editor.Current.UpdateChannel);
    Assert.Equal("stable", (string)Updates()["channel"]!);
  }
}
