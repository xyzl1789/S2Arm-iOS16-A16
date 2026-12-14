using S2A.Services;

namespace S2A.Android.Aot
{
    // Android 宿主界面直接登记共用 HostUi（services/S2A.Services/Host.cs），与 iOS 同一套策略：
    // 错误提示 / 选用户 / 手柄设置三个小程序零配置自动应答，其余未接界面报红一次后按契约回包、不停局。
    // 游戏软键盘和 iOS 一样走共用异步 TextInput：这里只在原生分发登记安卓输入框（AndroidTextInput），
    // 没有 HostApi（宿主夹具）或无人值守局时服务层退回共用零配置应答。
    internal static class AndroidHostUi
    {
        internal static HostUi Create(AndroidHostApi host = null)
        {
            if (host != null) AndroidTextInput.Provide(host);
            return new HostUi();
        }
    }
}
