using System.Runtime.InteropServices;

namespace KTN.Graphics
{
    public class RenderList
    {
        internal RenderList() { Scene = 0; ID = 0; }
        internal RenderList(ulong p_SceneHandle, uint p_ID)
        {
            Scene = p_SceneHandle;
            ID    = p_ID;
        }

        public ulong Scene { get; internal set; }
        public uint ID { get; internal set; }

        public bool IsValid()
        {
            return !(Scene == 0 || ID == 0);
        }

        public bool Destroy()
        {
            if (!IsValid())
                return false;

            return InternalCalls.Renderer_DestroyList(new RenderListHandle(Scene, ID));
        }

        public bool SubmitPrefab(Asset p_Prefab, Vector3 p_Position, Vector3 p_Scale, Vector3 p_Rot)
        {
            if (!IsValid())
                return false;

            if ((AssetType)p_Prefab.Type != AssetType.Prefab)
                return false;

            return InternalCalls.Renderer_SubmitObject(new RenderListHandle(Scene, ID), p_Prefab.GetHandle(), ref p_Position, ref p_Scale, ref p_Rot);
        }

        public bool SubmitGameObject(GameObject p_Object, Vector3 p_Position, Vector3 p_Scale, Vector3 p_Rot)
        {
            if (!IsValid())
                return false;

            if (!p_Object.IsValid())
                return false;

            return InternalCalls.Renderer_SubmitObject(new RenderListHandle(Scene, ID), p_Object.GetHandle(), ref p_Position, ref p_Scale, ref p_Rot);
        }

        public bool SubmitPrefab(Asset p_Prefab, WorldBody2D p_Body, Vector3 p_LocalPosition, Vector3 p_Scale, Vector3 p_LocalRotation)
        {
            if (!IsValid() || p_Body == null || !p_Body.IsValid || p_Body.SceneHandle != Scene || p_Prefab == null)
                return false;

            if ((AssetType)p_Prefab.Type != AssetType.Prefab)
                return false;

            return InternalCalls.Renderer_SubmitObjectWithWorldBody(new RenderListHandle(Scene, ID), p_Prefab.GetHandle(), ref p_LocalPosition, ref p_Scale, ref p_LocalRotation, p_Body.ID);
        }

        public bool SubmitPrefab(Asset p_Prefab, WorldBody2D p_Body)
        {
            return SubmitPrefab(p_Prefab, p_Body, Vector3.Zero, Vector3.One, Vector3.Zero);
        }

        public bool SubmitGameObject(GameObject p_Object, WorldBody2D p_Body, Vector3 p_LocalPosition, Vector3 p_Scale, Vector3 p_LocalRotation)
        {
            if (!IsValid() || p_Body == null || !p_Body.IsValid || p_Body.SceneHandle != Scene || p_Object == null || !p_Object.IsValid())
                return false;

            return InternalCalls.Renderer_SubmitObjectWithWorldBody(new RenderListHandle(Scene, ID), p_Object.GetHandle(), ref p_LocalPosition, ref p_Scale, ref p_LocalRotation, p_Body.ID);
        }

        public bool SubmitGameObject(GameObject p_Object, WorldBody2D p_Body)
        {
            return SubmitGameObject(p_Object, p_Body, Vector3.Zero, Vector3.One, Vector3.Zero);
        }

        public bool SubmitPrefab(Asset p_Prefab, Vector3 p_Position, Vector3 p_Scale)
        {
            return SubmitPrefab(p_Prefab, p_Position, p_Scale, Vector3.Zero);
        }

        public bool SubmitPrefab(Asset p_Prefab, Vector3 p_Position)
        {
            return SubmitPrefab(p_Prefab, p_Position, Vector3.One, Vector3.Zero);
        }

        public bool SubmitGameObject(GameObject p_Object, Vector3 p_Position, Vector3 p_Scale)
        {
            return SubmitGameObject(p_Object, p_Position, p_Scale, Vector3.Zero);
        }

        public bool SubmitGameObject(GameObject p_Object, Vector3 p_Position)
        {
            return SubmitGameObject(p_Object, p_Position, Vector3.One, Vector3.Zero);
        }
    }
}
