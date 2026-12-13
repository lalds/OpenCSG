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
    // Calls Generate Box UpdateCorner for real size changes inside the main model.
    // Measures native work across normal editor updates; does not simulate mouse picking.
    public static class GenerateSceneProfile
    {
        static readonly BindingFlags Flags=BindingFlags.Instance|BindingFlags.NonPublic;
        static GeneratorBox generator;
        static GeneratorBoxSettings settings;
        static SceneView view;
        static Vector3 origin;
        static int step,scenario=1,builds;
        static double nativeMs; static double ready;
        static double[] samples=new double[40];
        static Action restoreCounter;
        public static void Run()
        {
            NativeMethodBindings.RegisterUnityMethods();NativeMethodBindings.RegisterExternalMethods();
            EditorApplication.update+=Tick;Setup(); ready=EditorApplication.timeSinceStartup+3;
        }
        static void Set(Type type,string name,object value)
        {type.GetField(name,Flags).SetValue(generator,value);}
        static void Setup()
        {
            EditorSceneManager.OpenScene("Assets/VideoScene.unity");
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
            SelectionUtility.LastUsedModel=model;
            generator.UpdateBaseShape();InternalCSGModelManager.CheckForChanges(true);
            var preview=(CSGBrush[])typeof(GeneratorBase).GetField("generatedBrushes",Flags).GetValue(generator);
            if(preview[0].GetComponentInParent<CSGModel>()!=model)throw new Exception("Preview generated in wrong model");
            CSGSettings.SnapMode=SnapMode.GridSnapping;CSGSettings.SnapVector=Vector3.one;
            Tools.current=Tool.Rect;
            view=SceneView.GetWindow<SceneView>();view.Show();view.position=new Rect(50,50,900,700);view.Focus();
            view.LookAtDirect(origin+Vector3.one,Quaternion.Euler(90,0,0),6);view.orthographic=true;
            step=0;view.Repaint();
        }
        static void Tick()
        {
            try
            {
                if(EditorApplication.timeSinceStartup<ready){view.Repaint();return;}
                if(step==0)
                {
                    builds=0;
                    var original=InternalCSGModelManager.External.UpdateAllModelMeshes;
                    restoreCounter=()=>InternalCSGModelManager.External.UpdateAllModelMeshes=original;
                    InternalCSGModelManager.External.UpdateAllModelMeshes=()=>{var timer=Stopwatch.StartNew();bool changed=original();timer.Stop();nativeMs+=timer.Elapsed.TotalMilliseconds;if(changed)builds++;return changed;};
                }
                if(step<40)
                {
                    nativeMs=0; int oldBuilds=builds;
                    var timer=Stopwatch.StartNew();
                    generator.UpdateCorner(view.camera,1,origin+new Vector3(2+.05f*(step+1),0,2));
                    timer.Stop();samples[step]=timer.Elapsed.TotalMilliseconds;
                    UnityEngine.Debug.Log("GENERATE_SCENE step="+step+" total_ms="+samples[step]+" native_ms="+nativeMs+" builds="+(builds-oldBuilds)+" vertex="+settings.vertices[1].ToString("F3"));
                    step++;view.Repaint();return;
                }
                if(Math.Abs(settings.vertices[1].x-origin.x-4)>.001f)throw new Exception("Generate corner did not reach width 4");
                Array.Sort(samples);
                UnityEngine.Debug.Log("GENERATE_SCENE_RESULT scenario="+scenario+" builds="+builds+" median_ms="+samples[20]+" max_ms="+samples[39]+" height="+generator.Height);
                restoreCounter();
                generator.Cancel();UnityEngine.Object.DestroyImmediate(generator);
                EditorApplication.Exit(0);
            }
            catch(Exception e){UnityEngine.Debug.LogException(e);EditorApplication.Exit(1);}
        }
    }
}
#endif
