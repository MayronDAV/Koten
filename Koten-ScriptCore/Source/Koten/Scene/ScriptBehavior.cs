using KTN.Graphics;
using System;

namespace KTN
{
    public class ScriptBehavior : RuntimeComponent
    {
        protected ScriptBehavior()
            : base()
        {
        }

        public ScriptBehavior(ulong p_ID, ulong p_SceneHandle)
        {
            ID = p_ID;
            SceneHandle = p_SceneHandle;
            GameObject = new GameObject(ID, SceneHandle);
        }

        public ScriptBehavior(Object p_Object)
            : base(p_Object)
        {
            GameObject = new GameObject(p_Object);
        }

        public GameObject GameObject { get; internal set; }

        public bool IsValid()
        {
            return !(ID == 0 || SceneHandle == 0) && GameObject != null;
        }

        public bool HasComponent<T>() where T : Component, new()
        {
            return GameObject.HasComponent<T>();
        }

        public T GetComponent<T>() where T : Component, new()
        {
            return GameObject.GetComponent<T>();
        }

        public void Destroy(Object p_Object)
        {
            Object.DestroyObject(p_Object);
        }

        public GameObject FindWithUUID(ulong p_UUID)
        {
            var obj = new GameObject(p_UUID, SceneHandle);
            if (obj.IsValid())
                return obj;

            return null;
        }

        public Object Instantiate(Object p_Object, Vector3 p_Position, Vector3 p_Scale, Vector3 p_Rotation)
        {
            var obj = new Object(p_Object.ID, SceneHandle) { Type = p_Object.Type };

            var inst = Object.InstantiateObject(obj, p_Position, p_Scale, p_Rotation);
            return new Object(inst.ID, inst.SceneHandle, obj.Type);
        }

        public T Instantiate<T>(Object p_Object, Vector3 p_Position, Vector3 p_Scale, Vector3 p_Rotation) where T : Component, new()
        {
            var obj = new Object(p_Object.ID, SceneHandle) { Type = p_Object.Type };

            var inst = Object.InstantiateObject(obj, p_Position, p_Scale, p_Rotation);
            return new T() { ID = inst.ID, SceneHandle = inst.SceneHandle, Type = obj.Type };
        }

        public T GetScriptBehavior<T>(Object p_Object) where T : ScriptBehavior, new()
        {
            object instance = InternalCalls.GetScriptInstance(p_Object.ID);
            return instance as T;
        }
    }

} // namespace KTN
