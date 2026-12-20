namespace ECS3DLauncher.Services;

public static class UpdateFeeds
{
    // Null for a channel that has no feed yet.
    public static IUpdateFeed? For(UpdateChannel channel, IUpdateHttp http) =>
        channel == UpdateChannel.Nightly ? new NightlyReleaseFeed(http) : null;
}