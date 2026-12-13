#if UNITY_EDITOR
using System;
using System.Linq;
using System.Reflection;
using System.Diagnostics;
using System.Collections.Generic;
using UnityEngine;
using UnityEditor;
using UnityEditor.SceneManagement;
using RealtimeCSG.Components;
using RealtimeCSG.Legacy;
using InternalRealtimeCSG;
namespace RealtimeCSG.Recovery {
public static class HeavySceneProfile {
 static readonly BindingFlags F=BindingFlags.Instance|BindingFlags.NonPublic;
 static CSGBrush brush;static CSGModel model;static GeneratorBox generator;static GeneratorBoxSettings settings;
 static EditModePlace place;static EditModeMeshEdit edit;static SceneView view;
 static int mode,step,builds;static double ready,last,native;static Vector3 origin=new Vector3(-30,8,-51);
 static List<double> samples=new List<double>(),intervals=new List<double>();static Action restore;
 static bool dispatch;
 static int Steps {get{return Environment.CommandLine.Contains("-csgBurst")?8:24;}}
 static int Events {get{return Environment.CommandLine.Contains("-csgBurst")?8:1;}}
 static string Name {get{return new[]{"Place","Generate","Edit"}[mode];}}
 static void Set(Type type,object obj,string name,object value){type.GetField(name,F).SetValue(obj,value);}
 public static void Run(){NativeMethodBindings.RegisterUnityMethods();NativeMethodBindings.RegisterExternalMethods();EditorApplication.update+=Tick;SceneView.duringSceneGui+=OnGUI;Setup();}
 static void Setup(){
  EditorSceneManager.OpenScene("Assets/HeavyScene.unity");
  model=UnityEngine.Object.FindObjectsOfType<CSGModel>().OrderByDescending(m=>m.GetComponentsInChildren<CSGBrush>().Length).First();
  UnityEngine.Debug.Log("HEAVY_SETUP mode="+Name+" brushes="+model.GetComponentsInChildren<CSGBrush>().Length+" model="+model.name);
  Selection.activeGameObject=model.gameObject;SelectionUtility.LastUsedModel=model;
  EditModeManager.UpdateSelection(true);EditModeManager.EditMode=ToolEditMode.Place;
  if(mode==1){
   generator=ScriptableObject.CreateInstance<GeneratorBox>();generator.Init();
   settings=(GeneratorBoxSettings)typeof(GeneratorBox).GetField("settings",F).GetValue(generator);
   settings.AddPoint(origin);settings.AddPoint(origin+new Vector3(2,0,2));
   var field=typeof(GeneratorBase).GetField("editMode",F);field.SetValue(generator,Enum.Parse(field.FieldType,"ExtrudeShape"));
   Set(typeof(GeneratorBase),generator,"gridTangent",Vector3.right);Set(typeof(GeneratorBase),generator,"gridBinormal",Vector3.forward);
   Set(typeof(GeneratorBase),generator,"buildPlane",new RealtimeCSG.Legacy.CSGPlane(Vector3.up,origin));
   Set(typeof(GeneratorBase),generator,"brushPosition",origin+new Vector3(1,0,1));
   Set(typeof(GeneratorExtrudedBase),generator,"extrusionPoints",new[]{new ExtrusionPoint{Position=origin+new Vector3(1,0,1)},new ExtrusionPoint{Position=origin+new Vector3(1,2,1)}});
   generator.UpdateBaseShape();brush=((CSGBrush[])typeof(GeneratorBase).GetField("generatedBrushes",F).GetValue(generator))[0];
  }else{
   brush=BrushFactory.CreateCubeBrush(model.transform,"Performance subject",new Vector3(2,2,2));brush.transform.position=origin;
  }
  InternalCSGModelManager.CheckForChanges(true);
  if(brush.GetComponentInParent<CSGModel>()!=model)throw new Exception("Subject is outside loaded model");
  var selection=new FilteredSelection();selection.UpdateSelection(new HashSet<CSGNode>{brush},new HashSet<Transform>());
  if(mode==0){place=ScriptableObject.CreateInstance<EditModePlace>();place.SetTargets(selection);typeof(EditModePlace).GetMethod("UpdateTargetInfo",F).Invoke(place,null);}
  if(mode==2){
   edit=ScriptableObject.CreateInstance<EditModeMeshEdit>();edit.SetTargets(selection);
   var selected=(BrushSelection)typeof(EditModeMeshEdit).GetField("_brushSelection",F).GetValue(edit);selected.UpdateTargets();
   var state=selected.States[0];state.UpdatePoints(brush.ControlMesh);state.BackupPoints=(Vector3[])brush.ControlMesh.Vertices.Clone();
   float max=brush.ControlMesh.Vertices.Max(v=>v.x);
   for(int i=0;i<brush.ControlMesh.Vertices.Length;i++)if(Math.Abs(brush.ControlMesh.Vertices[i].x-max)<.001f)state.SelectPoint(i,SelectionType.Additive,false);
  }
  view=SceneView.GetWindow<SceneView>();view.Show();view.position=new Rect(50,50,900,700);view.LookAtDirect(origin,Quaternion.Euler(30,20,0),8);view.Repaint();
  step=0;ready=EditorApplication.timeSinceStartup+2;samples.Clear();intervals.Clear();
 }
 static void OnGUI(SceneView scene){
  if(scene!=view || !dispatch || Event.current.rawType!=EventType.MouseDrag)return;
  var begin=typeof(InternalCSGModelManager).GetMethod("BeginInteractiveChanges",BindingFlags.Static|BindingFlags.NonPublic);
  var scope=begin==null?null:(IDisposable)begin.Invoke(null,null);
  try{ApplyInputs();}finally{if(scope!=null)scope.Dispose();}
  Event.current.Use();
 }
 static void ApplyInputs(){
    for(int sample=1;sample<=Events;sample++){
     var offset=Vector3.right*(.05f*(step+sample/(float)Events));
     if(mode==0)typeof(EditModePlace).GetMethod("MoveObjects",F,null,new[]{typeof(Transform[]),typeof(Vector3)},null).Invoke(place,new object[]{new[]{brush.transform},offset});
     else if(mode==1)generator.UpdateCorner(view.camera,1,origin+new Vector3(2+offset.x,0,2));
     else typeof(EditModeMeshEdit).GetMethod("DoMoveControlPoints",F).Invoke(edit,new object[]{offset});
     InternalCSGModelManager.CheckForChanges();
    }
 }
 static void Tick(){try{
  if(EditorApplication.timeSinceStartup<ready){view.Repaint();return;}
  if(step==0){builds=0;var fn=InternalCSGModelManager.External.UpdateAllModelMeshes;restore=()=>InternalCSGModelManager.External.UpdateAllModelMeshes=fn;
   InternalCSGModelManager.External.UpdateAllModelMeshes=()=>{var t=Stopwatch.StartNew();bool changed=fn();native+=t.Elapsed.TotalMilliseconds;if(changed)builds++;return changed;};last=EditorApplication.timeSinceStartup;}
  if(step<Steps){
   if(step>0)intervals.Add((EditorApplication.timeSinceStartup-last)*1000);last=EditorApplication.timeSinceStartup;native=0;
   var timer=Stopwatch.StartNew();
   if(Events>1){dispatch=true;view.SendEvent(new Event{type=EventType.MouseDrag,button=0,mousePosition=new Vector2(400,300)});dispatch=false;}
   else ApplyInputs();
   InternalCSGModelManager.CheckForChanges();timer.Stop();samples.Add(timer.Elapsed.TotalMilliseconds);
   UnityEngine.Debug.Log("HEAVY_STEP mode="+Name+" step="+step+" ms="+samples.Last()+" native="+native+" width="+(brush.ControlMesh.Vertices.Max(v=>v.x)-brush.ControlMesh.Vertices.Min(v=>v.x)));
   step++;view.Repaint();return;
  }
  if(mode==0 && Math.Abs(brush.transform.position.x-origin.x-.05f*Steps)>.001f)throw new Exception("Place did not move");
  if(mode!=0 && Math.Abs(brush.ControlMesh.Vertices.Max(v=>v.x)-brush.ControlMesh.Vertices.Min(v=>v.x)-(2+.05f*Steps))>.001f)throw new Exception("Resize did not change width: "+Name);
  samples.Sort();intervals.Sort();UnityEngine.Debug.Log("HEAVY_RESULT mode="+Name+" median_ms="+samples[samples.Count/2]+" interval_ms="+intervals[intervals.Count/2]+" max_ms="+samples.Last()+" builds="+builds);
  restore();if(generator){generator.Cancel();UnityEngine.Object.DestroyImmediate(generator);generator=null;}if(place)UnityEngine.Object.DestroyImmediate(place);if(edit)UnityEngine.Object.DestroyImmediate(edit);
  if(++mode<3){Setup();return;}EditorApplication.Exit(0);
 }catch(Exception e){UnityEngine.Debug.LogException(e);EditorApplication.Exit(1);}}
}
}
#endif
