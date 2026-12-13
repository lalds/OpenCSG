#if UNITY_EDITOR
using System;
using System.Linq;
using System.Reflection;
using System.Diagnostics;
using UnityEngine;
using UnityEditor;
using UnityEditor.SceneManagement;
using RealtimeCSG.Components;
using InternalRealtimeCSG;

namespace RealtimeCSG.Recovery
{
    // Run in a disposable original-editor project with Assets/VideoScene.unity.
    // Uses actual Generate Box corner MouseDrag handling, including world snapping.
    public static class GenerateDragProfile
    {
        static readonly BindingFlags Flags=BindingFlags.Instance|BindingFlags.NonPublic;
        static GeneratorBox generator;
        static GeneratorBoxSettings settings;
        static SceneView view;
        static Vector3 origin;
        static Vector2 gui,unit,mouse;
        static int frame,step,scenario,builds;
        static double[] samples=new double[40];
        static bool running;
        static Action restoreCounter;
        public static void Run()
        {
            NativeMethodBindings.RegisterUnityMethods();NativeMethodBindings.RegisterExternalMethods();
            EditorApplication.update+=Tick;SceneView.duringSceneGui+=OnGUI;Setup();
        }
        static void Set(Type type,string name,object value)
        {type.GetField(name,Flags).SetValue(generator,value);}
        static void Setup()
        {
            if(scenario==0)EditorSceneManager.NewScene(NewSceneSetup.EmptyScene,NewSceneMode.Single);
            else EditorSceneManager.OpenScene("Assets/VideoScene.unity");
            var model=UnityEngine.Object.FindObjectsOfType<CSGModel>().FirstOrDefault(m=>m.name=="Model");
            if(!model)model=new GameObject("Generate Model").AddComponent<CSGModel>();
            origin=scenario==0?Vector3.zero:new Vector3(-30,8,-51);
            Selection.activeGameObject=model.gameObject;
            EditModeManager.UpdateSelection(true);EditModeManager.EditMode=ToolEditMode.Place;
            generator=ScriptableObject.CreateInstance<GeneratorBox>();generator.Init();
            settings=(GeneratorBoxSettings)typeof(GeneratorBox).GetField("settings",Flags).GetValue(generator);
            settings.AddPoint(origin);settings.AddPoint(origin+new Vector3(2,0,2));
            var mode=typeof(GeneratorBase).GetField("editMode",Flags);
            mode.SetValue(generator,Enum.Parse(mode.FieldType,"ExtrudeShape"));
            Set(typeof(GeneratorBase),"gridTangent",Vector3.right);
            Set(typeof(GeneratorBase),"gridBinormal",Vector3.forward);
            Set(typeof(GeneratorBase),"buildPlane",new RealtimeCSG.Legacy.CSGPlane(Vector3.up,origin));
            Set(typeof(GeneratorBase),"brushPosition",origin+new Vector3(1,0,1));
            Set(typeof(GeneratorExtrudedBase),"extrusionPoints",new[]{
                new ExtrusionPoint{Position=origin+new Vector3(1,0,1)},
                new ExtrusionPoint{Position=origin+new Vector3(1,2,1)}});
            generator.snapFunction=EditModeManager.SnapPointToGrid;
            generator.UpdateBaseShape();InternalCSGModelManager.CheckForChanges(true);
            CSGSettings.SnapMode=SnapMode.GridSnapping;CSGSettings.SnapVector=Vector3.one;
            Tools.current=Tool.Rect;
            view=SceneView.GetWindow<SceneView>();view.Show();view.position=new Rect(50,50,900,700);view.Focus();
            view.LookAtDirect(origin+Vector3.one,Quaternion.Euler(90,0,0),6);view.orthographic=true;
            frame=0;step=0;view.Repaint();
        }
        static void OnGUI(SceneView scene)
        {
            if(scene!=view||!generator)return;
            typeof(GeneratorBox).GetMethod("CreateControlIDs",Flags).Invoke(generator,null);
            if(running && Event.current.type==EventType.MouseDrag)GUIUtility.hotControl=settings.vertexIDs[1];
            gui=HandleUtility.WorldToGUIPoint(origin+new Vector3(2,0,2));
            unit=HandleUtility.WorldToGUIPoint(origin+new Vector3(3,0,2))-gui;
            typeof(GeneratorBox).GetMethod("HandleEditShapeEvents",Flags).Invoke(generator,new object[]{scene,new Rect(0,0,900,700)});
        }
        static void Tick()
        {
            try
            {
                if(++frame<40){view.Repaint();return;}
                if(step==0)
                {
                    builds=0;
                    var original=InternalCSGModelManager.External.UpdateAllModelMeshes;
                    restoreCounter=()=>InternalCSGModelManager.External.UpdateAllModelMeshes=original;
                    InternalCSGModelManager.External.UpdateAllModelMeshes=()=>{bool changed=original();if(changed)builds++;return changed;};
                    running=true;mouse=gui;
                }
                if(step<40)
                {
                    var next=gui+unit*(.05f*(step+1));
                    var timer=Stopwatch.StartNew();
                    view.SendEvent(new Event{type=EventType.MouseDrag,button=0,mousePosition=next,delta=next-mouse});
                    timer.Stop();samples[step]=timer.Elapsed.TotalMilliseconds;mouse=next;
                    UnityEngine.Debug.Log("GENERATE_STEP scenario="+scenario+" step="+step+" ms="+samples[step]+" vertex="+settings.vertices[1].ToString("F3"));
                    step++;view.Repaint();return;
                }
                running=false;GUIUtility.hotControl=0;
                if(Math.Abs(settings.vertices[1].x-origin.x-4)>.001f)throw new Exception("Generate corner did not reach width 4");
                Array.Sort(samples);
                UnityEngine.Debug.Log("GENERATE_RESULT scenario="+scenario+" builds="+builds+" median_ms="+samples[20]+" max_ms="+samples[39]+" height="+generator.Height);
                restoreCounter();
                generator.Cancel();UnityEngine.Object.DestroyImmediate(generator);
                if(++scenario<2){Setup();return;}
                EditorApplication.Exit(0);
            }
            catch(Exception e){UnityEngine.Debug.LogException(e);EditorApplication.Exit(1);}
        }
    }
}
#endif
