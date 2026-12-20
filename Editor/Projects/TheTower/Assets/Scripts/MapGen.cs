using KTN;
using KTN.Graphics;
using System;
using System.Collections.Generic;
using System.Numerics;
using TW.GEN;


namespace TW
{
    public class Gen : ScriptBehavior
    {
        public Asset Door;
        public Asset Ground;
        public Asset Wall;
        public Asset Player;
        public bool UseVersion2 = false;
        public bool Draw100 = true;

        private string m_Map;
        private string[] m_Map2;

        void OnCreate()
        {
            m_Map    = "#####D######.........##.........##.........##..#......##..#......##..######.##.........##.........##.........############";
            m_Map2   = new string[]{
                "#####D################################",
                "#..........#.........................#",
                "#..................#........#........#",
                "#..........##........................#",
                "#...#......#........#................#",
                "#........................#........#..#",
                "#...............#........##..........#",
                "#..........#..............#..........#",
                "#.................#..................#",
                "#...#...........................#....#",
                "#.............#........#.............#",
                "#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.##",
                "##.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#",
                "#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.##",
                "##.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#",
                "#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.##",
                "##.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#",
                "#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.##",
                "##.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#",
                "#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.##",
                "##.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#",
                "#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.##",
                "##.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#.#",
                "######################################"
            };

            if (Door == null   || !Door.IsValid()   || 
                Ground == null || !Ground.IsValid() || 
                Wall == null   || !Wall.IsValid()   || 
                Player == null || !Player.IsValid())
            {
                return;
            }

            Instantiate(Player, new Vector3(-3.0f, -3.0f, 0.01f), Vector3.One, Vector3.Zero);

            if (Draw100)
            {
                var list = this.CreateRenderList();
                
                bool change = true;
                int max     = 101;
                for (int y = 0; y < max; ++y)
                {
                    // top and bottom border
                    if (y == 0 || y == (max - 1))
                    {
                        /*var body =*/ this.CreateStaticBox(
                            new Vector2(max / 2.0f, y), // Position
                            new Vector2((max + 1), 1.0f),     // Scale
                            0.0f,                             // Rotation
                            false                             // IsTrigger
                        );
                    }

                    for (int x = 0; x < max; ++x) 
                    {
                        //Instantiate(Ground, new Vector3(x, y, 0.0f), Vector3.One, Vector3.Zero);
                        if (!list.SubmitPrefab(Ground, new Vector3(change ? x : x + 1.0f, y, 0.0f), Vector3.One, Vector3.Zero))
                        {
                            Console.WriteLine($"Failed to submit prefab 'Ground' on x: {x}, y: {y}");
                        }
                        change = !change;
                    }
                }
                return;
            }

            //List<MapRect> rectangles = MapGenerator.Generate(m_Map, 11, 11, 1.0f);
            List<MapRect> rectangles = UseVersion2 ? MapGenerator.Generate(m_Map2, 38, 1.0f) : MapGenerator.Generate(m_Map, 11, 11, 1.0f);
            var rects = new Dictionary<char, List<MapRect>>();
            foreach (MapRect rect in rectangles)
            {
                if (!rects.ContainsKey(rect.Type))
                    rects[rect.Type] = new List<MapRect>();

                rects[rect.Type].Add(rect);
            }

            foreach (List<MapRect> rectList in rects.Values)
            {
                if (rectList[0].Type != 'D')
                    continue;

                foreach (MapRect rect in rectList)
                {
                    Instantiate(Door, rect.Position, rect.Scale, Vector3.Zero);
                }
            }

            foreach (List<MapRect> rectList in rects.Values)
            {
                if (rectList[0].Type != '#')
                    continue;

                foreach (MapRect rect in rectList)
                {
                    Instantiate(Wall, rect.Position, rect.Scale, Vector3.Zero);
                }
            }


            RenderList groundList = null;
            foreach (List<MapRect> rectList in rects.Values)
            {
                if (rectList[0].Type != '.')
                    continue;

                if (groundList == null)
                    groundList = this.CreateRenderList();   

                foreach (MapRect rect in rectList)
                {
                    Instantiate(Ground, rect.Position, rect.Scale, Vector3.Zero);
                    // if (!groundList.SubmitPrefab(Ground, rect.Position, rect.Scale, Vector3.Zero))
                    // {
                    //     Console.WriteLine($"Failed to submit prefab 'Ground' on x: {rect.Position.X}, y: {rect.Position.Y}");
                    // }
                }
            }
        }

        void OnUpdate()
        {
        }
    }

} // namespace TW