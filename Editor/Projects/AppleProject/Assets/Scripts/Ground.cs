using KTN;
using System;


namespace Apple
{	
	public class Ground : ScriptBehavior
	{
		void OnCollisionEnter(ulong p_ID, bool p_IsWorldBody)
		{
			if (p_IsWorldBody)
				return;

			Console.WriteLine($"Ground.OnCollisionEnter: {p_ID}");

			var gameObject = FindWithUUID(p_ID);
			if (gameObject == null || !gameObject.IsValid())
			{
				Console.WriteLine("Failed to find game object!");
				return;
			}

			var tc = gameObject.GetComponent<TagComponent>();
			var tag = tc.Tag;
			if (tag == "Apple" || tag == "Can")
				Destroy(gameObject);
		}
	}
} // namespace Apple