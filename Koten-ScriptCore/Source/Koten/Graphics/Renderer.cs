using System;

namespace KTN.Graphics
{
    public static class Renderer
    {
        public static RenderList CreateRenderList(this ScriptBehavior p_Script)
        {
            if (!p_Script.IsValid())
                return new RenderList(0, 0);

            uint id = InternalCalls.Renderer_CreateRenderList(p_Script.SceneHandle);
            return new RenderList(p_Script.SceneHandle, id);
        }
    }
}
