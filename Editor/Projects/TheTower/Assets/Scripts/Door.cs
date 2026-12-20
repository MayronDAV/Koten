using KTN;
using System;


namespace TW
{
    public class Door : ScriptBehavior
    {
        void OnCreate()
        {
        }

        void OnTriggerEnter(ulong p_ID, bool p_IsWorldBody)
        {
            Console.WriteLine($"Door Triggered by {p_IsWorldBody ? "WorldBody" : "Entity"} ID: {p_ID}");

            if (p_IsWorldBody)
                return;

            var gameObject = FindWithUUID(p_ID);
            if (gameObject == null || !gameObject.IsValid())
            {
                Console.WriteLine("Failed to find game object!");
                return;
            }

            var tc = gameObject.GetComponent<TagComponent>();
            var tag = tc.Tag;

            if (tag == "Player")
            {
                Console.WriteLine($"Door Triggered by Player: {p_ID}");
            }
        }

        void OnUpdate()
        {
        }
    }


} // namespace TW