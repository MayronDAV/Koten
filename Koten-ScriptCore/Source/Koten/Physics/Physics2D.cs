namespace KTN
{
    public sealed class WorldBody2D
    {
        internal WorldBody2D(ulong p_SceneHandle, ulong p_ID)
        {
            SceneHandle = p_SceneHandle;
            ID = p_ID;
        }

        public ulong SceneHandle { get; private set; }
        public ulong ID { get; private set; }
        public bool IsValid => SceneHandle != 0 && ID != ulong.MaxValue;

        public Vector2 Position
        {
            get
            {
                InternalCalls.B2_GetWorldBodyPosition(SceneHandle, ID, out Vector2 position);
                return position;
            }
            set => InternalCalls.B2_SetWorldBodyPosition(SceneHandle, ID, ref value);
        }

        public float RotationRadians
        {
            get
            {
                InternalCalls.B2_GetWorldBodyRotation(SceneHandle, ID, out float rotation);
                return rotation;
            }
            set => InternalCalls.B2_SetWorldBodyRotation(SceneHandle, ID, value);
        }

        public Vector2 LinearVelocity
        {
            get
            {
                InternalCalls.B2_GetWorldBodyLinearVelocity(SceneHandle, ID, out Vector2 velocity);
                return velocity;
            }
            set => InternalCalls.B2_SetWorldBodyLinearVelocity(SceneHandle, ID, ref value);
        }

        public bool SetBoxSize(Vector2 p_Size) => IsValid && InternalCalls.B2_SetWorldBodyBoxSize(SceneHandle, ID, ref p_Size);
        public bool SetCircleRadius(float p_Radius) => IsValid && InternalCalls.B2_SetWorldBodyCircleRadius(SceneHandle, ID, p_Radius);

        public bool Destroy()
        {
            if (!IsValid || !InternalCalls.B2_DestroyWorldBody(SceneHandle, ID))
                return false;

            SceneHandle = 0;
            ID = ulong.MaxValue;
            return true;
        }
    }

    public static class Physics2D
    {
        public static WorldBody2D CreateStaticBox(this ScriptBehavior p_Script, Vector2 p_Position, Vector2 p_Size, float p_RotationRadians = 0.0f, bool p_IsTrigger = false)
        {
            if (p_Script == null || !p_Script.IsValid())
                return null;

            ulong id = InternalCalls.B2_CreateStaticBox(p_Script.SceneHandle, ref p_Position, ref p_Size, p_RotationRadians, p_IsTrigger);
            return id == ulong.MaxValue ? null : new WorldBody2D(p_Script.SceneHandle, id);
        }

        public static WorldBody2D CreateStaticCircle(this ScriptBehavior p_Script, Vector2 p_Position, float p_Radius, bool p_IsTrigger = false)
        {
            if (p_Script == null || !p_Script.IsValid())
                return null;

            ulong id = InternalCalls.B2_CreateStaticCircle(p_Script.SceneHandle, ref p_Position, p_Radius, p_IsTrigger);
            return id == ulong.MaxValue ? null : new WorldBody2D(p_Script.SceneHandle, id);
        }

        public static WorldBody2D CreateRigidbodyBox(this ScriptBehavior p_Script, Vector2 p_Position, Vector2 p_Size, float p_RotationRadians = 0.0f, float p_Mass = 1.0f, float p_GravityScale = 1.0f, bool p_FixedRotation = false, bool p_IsTrigger = false)
        {
            if (p_Script == null || !p_Script.IsValid())
                return null;

            ulong id = InternalCalls.B2_CreateRigidbodyBox(p_Script.SceneHandle, ref p_Position, ref p_Size, p_RotationRadians, p_Mass, p_GravityScale, p_FixedRotation, p_IsTrigger);
            return id == ulong.MaxValue ? null : new WorldBody2D(p_Script.SceneHandle, id);
        }

        public static WorldBody2D CreateRigidbodyCircle(this ScriptBehavior p_Script, Vector2 p_Position, float p_Radius, float p_Mass = 1.0f, float p_GravityScale = 1.0f, bool p_FixedRotation = false, bool p_IsTrigger = false)
        {
            if (p_Script == null || !p_Script.IsValid())
                return null;

            ulong id = InternalCalls.B2_CreateRigidbodyCircle(p_Script.SceneHandle, ref p_Position, p_Radius, p_Mass, p_GravityScale, p_FixedRotation, p_IsTrigger);
            return id == ulong.MaxValue ? null : new WorldBody2D(p_Script.SceneHandle, id);
        }
    }
}
