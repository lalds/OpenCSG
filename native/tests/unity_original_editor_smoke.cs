#if UNITY_EDITOR
using System;
using System.IO;
using System.Collections.Generic;
using System.Reflection;
using UnityEngine;
using UnityEditor;
using UnityEditor.SceneManagement;
using RealtimeCSG.Components;
using RealtimeCSG.Foundation;
using RealtimeCSG.Legacy;
using InternalRealtimeCSG;

namespace RealtimeCSG.Recovery
{
    public static class OriginalEditorSmoke
    {
        private static CSGModel model;
        private static CSGBrush solid,cutter;
        private static double deadline,ready;
        private static int step,checks;
        private static int editorErrors;
        private static void Require(bool value,string text)
        { if(!value)throw new InvalidOperationException("Original editor step "+step+": "+text);++checks; }
        private static double Volume()
        {
            var tree=(CSGTree)new CSGTreeNode { nodeID=model.modelNodeID };
            var descriptions=tree.GetMeshDescriptions(new[] {new MeshQuery(LayerUsageFlags.Renderable,vertexChannels:VertexChannelFlags.All)},VertexChannelFlags.All);
            if(descriptions==null)return 0;
            double volume=0;
            foreach(var description in descriptions)
            {
                var data=tree.GetGeneratedMesh(description); Require(data!=null,"Original GetGeneratedMesh failed");
                for(int i=0;i<data.indices.Length;i+=3)
                {
                    Vector3 a=data.positions[data.indices[i]],b=data.positions[data.indices[i+1]],c=data.positions[data.indices[i+2]];
                    volume+=a.x*((double)b.y*c.z-(double)b.z*c.y)+a.y*((double)b.z*c.x-(double)b.x*c.z)+a.z*((double)b.x*c.y-(double)b.y*c.x);
                }
            }
            return volume/6;
        }
        private static void UpdateModel()
        {
            InternalCSGModelManager.CheckForChanges(forceHierarchyUpdate:true);
            InternalCSGModelManager.UpdateMeshes(forceUpdate:true);
        }
        private static void CountErrors(string message,string stack,LogType type)
        { if(type==LogType.Error||type==LogType.Exception||type==LogType.Assert)++editorErrors; }
        private static void CheckMaterialsAndPreview()
        {
            foreach(string name in new[]{"Wall","Floor","Window","Metal"})
            {
                var material=MaterialUtility.GetRuntimeMaterial(name);
                Require(material&&material.shader&&material.shader.name=="Standard",name+" has missing/wrong built-in shader");
                Require(name=="Metal"?material.GetTexture("_MetallicGlossMap"):material.mainTexture,name+" lost its texture");
                Require(material.renderQueue<2500&&material.GetFloat("_ZWrite")==1,name+" became transparent");
                Require(MaterialUtility.GetRuntimeMaterial(name)==material,"Bundled material getter changed identity");
            }
            var preview=new GameObject("Temporary Generate group");preview.transform.SetParent(model.transform,false);
            var group=preview.AddComponent<RealtimeCSG.Components.CSGOperation>();
            for(int op=0;op<3;++op)
            {
                group.OperationType=(CSGOperationType)op;UpdateModel();
                Require(Math.Abs(Volume()-(op==2?0:10))<1e-4,"Empty group operation "+op+" failed");
            }
            group.OperationType=CSGOperationType.Additive;
            cutter.transform.SetParent(preview.transform,false);UpdateModel();
            Require(Math.Abs(Volume()-12)<1e-4,"Group containing only cutter must be empty");
            cutter.transform.SetParent(model.transform,false);UnityEngine.Object.DestroyImmediate(preview);UpdateModel();
            Require(Math.Abs(Volume()-10)<1e-4,"Preview removal changed final solid");

            // Supply the two base corners and extrusion that the mouse normally
            // supplies, then use the actual original Box generation pipeline.
            Selection.activeGameObject=solid.gameObject;
            var generator=ScriptableObject.CreateInstance<GeneratorBox>();generator.Init();
            var settings=(GeneratorBoxSettings)typeof(GeneratorBox).GetField("settings",BindingFlags.Instance|BindingFlags.NonPublic).GetValue(generator);
            settings.AddPoint(new Vector3(10,0,0));settings.AddPoint(new Vector3(12,0,2));
            var generatorType=typeof(GeneratorBase);
            var editMode=generatorType.GetField("editMode",BindingFlags.Instance|BindingFlags.NonPublic);
            editMode.SetValue(generator,Enum.Parse(editMode.FieldType,"ExtrudeShape"));
            generatorType.GetField("gridTangent",BindingFlags.Instance|BindingFlags.NonPublic).SetValue(generator,Vector3.right);
            generatorType.GetField("gridBinormal",BindingFlags.Instance|BindingFlags.NonPublic).SetValue(generator,Vector3.forward);
            generatorType.GetField("brushPosition",BindingFlags.Instance|BindingFlags.NonPublic).SetValue(generator,new Vector3(11,0,1));
            typeof(GeneratorExtrudedBase).GetField("extrusionPoints",BindingFlags.Instance|BindingFlags.NonPublic).SetValue(generator,
                new[]{new ExtrusionPoint{Position=new Vector3(11,0,1)},new ExtrusionPoint{Position=new Vector3(11,2,1)}});
            generator.CurrentCSGOperationType=CSGOperationType.Additive;
            Require(generator.UpdateBaseShape(),"Original Box Generate failed");UpdateModel();
            Require(Math.Abs(Volume()-18)<1e-4,"Original Box preview volume differs: "+Volume());
            Undo.IncrementCurrentGroup();generator.Height=3;UpdateModel();
            Require(Math.Abs(Volume()-22)<1e-4,"Original Box resize failed");
            Undo.FlushUndoRecordObjects();
            Undo.UndoRedoCallback reconcile=()=>generator.UndoRedoPerformed();
            Undo.undoRedoPerformed+=reconcile;
            try
            {
                Undo.PerformUndo();UpdateModel();
                Require(Math.Abs(generator.Height-2)<1e-4&&Math.Abs(Volume()-18)<1e-4,"Generator Undo failed");
                Undo.PerformRedo();UpdateModel();
                Require(Math.Abs(generator.Height-3)<1e-4&&Math.Abs(Volume()-22)<1e-4,"Generator Redo failed: height "+generator.Height+" volume "+Volume());
            }
            finally{Undo.undoRedoPerformed-=reconcile;}
            // Generate corner dragging must publish once, then leave identical snapped
            // positions alone. Check actual CSG output and the generator Undo lifecycle.
            Undo.IncrementCurrentGroup();
            generator.UpdateCorner(null,1,new Vector3(14,0,2));
            Require(Math.Abs(Volume()-34)<1e-4,"Generate corner resize volume differs");
            int generation=InternalCSGModelManager.MeshGeneration;
            InternalCSGModelManager.CheckForChanges();
            Require(InternalCSGModelManager.MeshGeneration==generation,"Generate corner left a deferred transform/mesh rebuild");
            var generated=(CSGBrush[])generatorType.GetField("generatedBrushes",BindingFlags.Instance|BindingFlags.NonPublic).GetValue(generator);
            var mesh=generated[0].ControlMesh;
            for(int i=0;i<32;i++)generator.UpdateCorner(null,1,new Vector3(14,0,2));
            Require(InternalCSGModelManager.MeshGeneration==generation,"Unchanged Generate corner rebuilt CSG");
            Require(ReferenceEquals(mesh,generated[0].ControlMesh),"Unchanged Generate corner copied geometry");
            Undo.FlushUndoRecordObjects();Undo.undoRedoPerformed+=reconcile;
            try
            {
                Undo.PerformUndo();UpdateModel();
                Require(Math.Abs(Volume()-22)<1e-4,"Generate corner Undo failed");
                Undo.PerformRedo();UpdateModel();
                Require(Math.Abs(Volume()-34)<1e-4,"Generate corner Redo failed");
            }
            finally{Undo.undoRedoPerformed-=reconcile;}
            generator.UpdateCorner(null,1,new Vector3(12,0,2));
            Require(Math.Abs(Volume()-22)<1e-4,"Generate corner return to origin failed");
            generation=InternalCSGModelManager.MeshGeneration;
            InternalCSGModelManager.CheckForChanges();
            Require(InternalCSGModelManager.MeshGeneration==generation,"Returning Generate corner left a deferred rebuild");
            generator.UpdateCorner(null,1,new Vector3(9,0,2));
            Require(Math.Abs(Volume()-16)<1e-4,"Generate corner crossing opposite corner failed");
            var previousEvent=Event.current;generation=InternalCSGModelManager.MeshGeneration;
            try
            {
                Event.current=new Event{type=EventType.MouseDrag,button=0};
                using(InternalCSGModelManager.BeginInteractiveChanges())
                for(int i=1;i<=32;i++)generator.UpdateCorner(null,1,new Vector3(12+i*.05f,0,2));
                Require(InternalCSGModelManager.MeshGeneration==generation,"Generate drag rebuilt intermediate corners");
            }
            finally{Event.current=previousEvent;}
            InternalCSGModelManager.CheckForChanges();
            Require(InternalCSGModelManager.MeshGeneration==generation+1&&Math.Abs(Volume()-31.6)<1e-3,
                "Generate drag flush lost its latest corner");
            generator.Cancel();UnityEngine.Object.DestroyImmediate(generator);UpdateModel();
            Require(Math.Abs(Volume()-10)<1e-4,"Original Generate Cancel failed");
            Require(editorErrors==0,"Original editor logged "+editorErrors+" errors during lifecycle");
        }
        private static void CheckPlaceResize()
        {
            var original=model;var selected=Selection.activeObject;var pivot=Tools.pivotRotation;
            var root=new GameObject("Place resize regression");
            EditModePlace place=null;
            try
            {
                model=root.AddComponent<CSGModel>();
                var box=BrushFactory.CreateCubeBrush(root.transform,"Resize box",new Vector3(2,2,2));
                Selection.activeGameObject=box.gameObject;Tools.pivotRotation=PivotRotation.Global;UpdateModel();
                place=ScriptableObject.CreateInstance<EditModePlace>();
                var selection=new FilteredSelection();
                selection.UpdateSelection(new HashSet<CSGNode>{box},new HashSet<Transform>());place.SetTargets(selection);
                var type=typeof(EditModePlace);var flags=BindingFlags.Instance|BindingFlags.NonPublic;
                var begin=type.GetMethod("UpdateTargetInfo",flags);
                var face=type.GetMethod("MoveBoundsCenter",flags);var edge=type.GetMethod("MoveBoundsEdge",flags);
                Action<MethodInfo,int,Vector3> resize=(method,index,offset)=>
                    method.Invoke(place,new object[]{null,index,offset,Vector3.zero,SnapMode.None});
                int generation=InternalCSGModelManager.MeshGeneration;
                resize(face,1,Vector3.zero);InternalCSGModelManager.CheckForChanges();
                Require(InternalCSGModelManager.MeshGeneration==generation,"Zero resize rebuilt CSG");
                Undo.IncrementCurrentGroup();
                resize(face,1,Vector3.right);InternalCSGModelManager.CheckForChanges();
                Require(Math.Abs(Volume()-12)<1e-4,"Place side resize volume differs");
                generation=InternalCSGModelManager.MeshGeneration;
                var mesh=box.ControlMesh;var shape=box.Shape;
                for(int i=0;i<32;i++){resize(face,1,Vector3.right);InternalCSGModelManager.CheckForChanges();}
                Require(InternalCSGModelManager.MeshGeneration==generation,"Repeated side resize rebuilt CSG");
                Require(ReferenceEquals(mesh,box.ControlMesh)&&ReferenceEquals(shape,box.Shape),"Repeated side resize copied source data");
                resize(face,1,Vector3.zero);InternalCSGModelManager.CheckForChanges();
                Require(Math.Abs(Volume()-8)<1e-4,"Dragging side back to its origin was skipped");
                generation=InternalCSGModelManager.MeshGeneration;
                resize(face,1,Vector3.zero);InternalCSGModelManager.CheckForChanges();
                Require(InternalCSGModelManager.MeshGeneration==generation,"Repeated origin resize rebuilt CSG");
                resize(face,1,Vector3.right);InternalCSGModelManager.CheckForChanges();
                Undo.FlushUndoRecordObjects();
                Undo.UndoRedoCallback reconcile=()=>{place.UndoRedoPerformed();};
                Undo.undoRedoPerformed+=reconcile;
                try
                {
                    Undo.PerformUndo();InternalCSGModelManager.CheckForChanges(true);
                    Require(Math.Abs(Volume()-8)<1e-4,"Side resize Undo failed");
                    Undo.PerformRedo();InternalCSGModelManager.CheckForChanges(true);
                    Require(Math.Abs(Volume()-12)<1e-4,"Side resize Redo failed");
                }
                finally{Undo.undoRedoPerformed-=reconcile;}
                begin.Invoke(place,null);
                resize(face,1,Vector3.right);InternalCSGModelManager.CheckForChanges();
                Require(Math.Abs(Volume()-16)<1e-4,"New drag reused stale side offset");
                begin.Invoke(place,null);
                generation=InternalCSGModelManager.MeshGeneration;
                resize(edge,0,Vector3.zero);InternalCSGModelManager.CheckForChanges();
                Require(InternalCSGModelManager.MeshGeneration==generation,"Zero edge resize rebuilt CSG");
                resize(edge,0,new Vector3(-1,-1,-1));InternalCSGModelManager.CheckForChanges();
                double edgeVolume=Volume();
                Require(Math.Abs(edgeVolume-16)>1e-3,"Edge resize did not change the box");
                generation=InternalCSGModelManager.MeshGeneration;
                for(int i=0;i<32;i++){resize(edge,0,new Vector3(-1,-1,-1));InternalCSGModelManager.CheckForChanges();}
                Require(InternalCSGModelManager.MeshGeneration==generation&&Math.Abs(Volume()-edgeVolume)<1e-4,
                    "Repeated edge resize rebuilt or changed CSG");
            }
            finally
            {
                if(place)UnityEngine.Object.DestroyImmediate(place);
                UnityEngine.Object.DestroyImmediate(root);model=original;
                Selection.activeObject=selected;Tools.pivotRotation=pivot;UpdateModel();
            }
        }
        private static void CheckOutputChunks()
        {
            var original=model;var root=new GameObject("Stable output chunks regression");
            try
            {
                model=root.AddComponent<CSGModel>();CSGBrush last=null;
                using(InternalCSGModelManager.BeginInteractiveChanges())
                for(int i=0;i<192;++i)
                {
                    last=BrushFactory.CreateCubeBrush(root.transform,"Chunk cube",Vector3.one);
                    last.transform.localPosition=new Vector3(i*3,0,0);
                }
                UpdateModel();
                var before=new Dictionary<Mesh,Vector3[]>();
                foreach(var instance in model.generatedMeshes.GetComponentsInChildren<GeneratedMeshInstance>(true))
                    if(instance.RenderSurfaceType==RenderSurfaceType.Normal && instance.SharedMesh)
                        before[instance.SharedMesh]=instance.SharedMesh.vertices;
                Require(before.Count>=3,"Large Unity model did not receive stable render chunks");
                last.transform.localPosition+=Vector3.up*2;InternalCSGModelManager.CheckForChanges();
                int unchanged=0;double volume=0;float maxY=float.NegativeInfinity;
                foreach(var instance in model.generatedMeshes.GetComponentsInChildren<GeneratedMeshInstance>(true))
                {
                    if(instance.RenderSurfaceType!=RenderSurfaceType.Normal || !instance.SharedMesh)continue;
                    var mesh=instance.SharedMesh;var vertices=mesh.vertices;var indices=mesh.triangles;
                    Vector3[] old;
                    if(before.TryGetValue(mesh,out old) && System.Linq.Enumerable.SequenceEqual(old,vertices))++unchanged;
                    foreach(var point in vertices)maxY=Mathf.Max(maxY,instance.transform.TransformPoint(point).y);
                    for(int t=0;t<indices.Length;t+=3)
                    {
                        var a=instance.transform.TransformPoint(vertices[indices[t]]);
                        var b=instance.transform.TransformPoint(vertices[indices[t+1]]);
                        var c=instance.transform.TransformPoint(vertices[indices[t+2]]);
                        volume+=a.x*((double)b.y*c.z-(double)b.z*c.y)+a.y*((double)b.z*c.x-(double)b.x*c.z)+a.z*((double)b.x*c.y-(double)b.y*c.x);
                    }
                }
                Require(unchanged>=before.Count-1,"Local move rewrote unrelated Unity mesh chunks");
                Require(Math.Abs(volume/6-192)<.01 && Math.Abs(maxY-2.5f)<1e-4,
                    "Unity render chunks lost geometry or kept a stale moved cube");
            }
            finally{UnityEngine.Object.DestroyImmediate(root);model=original;UpdateModel();}
        }
        private static void CheckDeferredDrag()
        {
            var original=model;var selected=Selection.activeObject;var previousEvent=Event.current;
            var root=new GameObject("Deferred drag regression");
            try
            {
                model=root.AddComponent<CSGModel>();
                var box=BrushFactory.CreateCubeBrush(root.transform,"Drag box",new Vector3(2,2,2));UpdateModel();
                int generation=InternalCSGModelManager.MeshGeneration;
                Event.current=new Event{type=EventType.MouseDrag,button=0};
                using(InternalCSGModelManager.BeginInteractiveChanges())
                for(int i=1;i<=32;++i)
                {
                    box.transform.position=Vector3.right*(i*.1f);
                    InternalCSGModelManager.CheckForChanges();
                    InternalCSGModelManager.UpdateRemoteMeshes();
                }
                Require(InternalCSGModelManager.MeshGeneration==generation,"Drag burst rebuilt intermediate geometry");
                Event.current=previousEvent;InternalCSGModelManager.FlushInteractiveChanges();
                Require(InternalCSGModelManager.MeshGeneration==generation+1,"Mouse release did not flush the drag burst exactly once");
                var tree=(CSGTree)new CSGTreeNode{nodeID=model.modelNodeID};
                var descriptions=tree.GetMeshDescriptions(new[]{new MeshQuery(LayerUsageFlags.Renderable,vertexChannels:VertexChannelFlags.All)},VertexChannelFlags.All);
                float maxX=float.NegativeInfinity;
                foreach(var description in descriptions)foreach(var v in tree.GetGeneratedMesh(description).positions)maxX=Mathf.Max(maxX,v.x);
                Require(Math.Abs(maxX-4.2f)<1e-4&&Math.Abs(Volume()-8)<1e-4,"Drag flush published an old position");
                Event.current=new Event{type=EventType.MouseDrag,button=0};
                using(InternalCSGModelManager.BeginInteractiveChanges())
                {
                    box.transform.position=Vector3.right*5;InternalCSGModelManager.CheckForChanges();
                    generation=InternalCSGModelManager.MeshGeneration;
                    InternalCSGModelManager.UpdateMeshes(forceUpdate:true);
                }
                Require(InternalCSGModelManager.MeshGeneration==generation+1,"Explicit forced rebuild was deferred");
                descriptions=tree.GetMeshDescriptions(new[]{new MeshQuery(LayerUsageFlags.Renderable,vertexChannels:VertexChannelFlags.All)},VertexChannelFlags.All);
                maxX=float.NegativeInfinity;
                foreach(var description in descriptions)foreach(var v in tree.GetGeneratedMesh(description).positions)maxX=Mathf.Max(maxX,v.x);
                Require(Math.Abs(maxX-6)<1e-4,"Forced rebuild did not flush the latest drag transform");
                // Save/commit may force publication after MouseDrag has ended but
                // before the next editor update. It must still synchronize sources.
                Event.current=previousEvent;generation=InternalCSGModelManager.MeshGeneration;
                using(InternalCSGModelManager.BeginInteractiveChanges())
                {
                    box.transform.position=Vector3.right*7;InternalCSGModelManager.CheckForChanges();
                }
                InternalCSGModelManager.UpdateMeshes(forceUpdate:true);
                Require(InternalCSGModelManager.MeshGeneration==generation+1,"Post-drag forced update did not flush once");
                descriptions=tree.GetMeshDescriptions(new[]{new MeshQuery(LayerUsageFlags.Renderable,vertexChannels:VertexChannelFlags.All)},VertexChannelFlags.All);
                maxX=float.NegativeInfinity;
                foreach(var description in descriptions)foreach(var v in tree.GetGeneratedMesh(description).positions)maxX=Mathf.Max(maxX,v.x);
                Require(Math.Abs(maxX-8)<1e-4,"Post-drag forced publication saved a stale transform");
            }
            finally
            {
                Event.current=previousEvent;UnityEngine.Object.DestroyImmediate(root);
                model=original;Selection.activeObject=selected;UpdateModel();
            }
        }
        private static void CheckSphereAndPlace()
        {
            var place=ScriptableObject.CreateInstance<EditModePlace>();
            var selection=new FilteredSelection();
            selection.UpdateSelection(new HashSet<CSGNode>{solid,cutter},new HashSet<Transform>());place.SetTargets(selection);
            var hover=typeof(EditModePlace).GetField("hoverOnTarget",BindingFlags.Instance|BindingFlags.NonPublic);
            hover.SetValue(place,1);
            selection.UpdateSelection(new HashSet<CSGNode>{solid},new HashSet<Transform>());place.SetTargets(selection);
            Require((int)hover.GetValue(place)==-1,"Place retained hover from previous selection");
            hover.SetValue(place,0);place.UndoRedoPerformed();
            Require((int)hover.GetValue(place)==-1,"Place retained hover across Undo");
            UnityEngine.Object.DestroyImmediate(place);

            int splits=CSGSettings.SphereSplits;bool hemi=CSGSettings.HemiSphereMode;
            GeneratorSphere sphere=null;
            try
            {
                foreach(bool hemisphere in new[]{false,true})
                foreach(int subdivision in new[]{1,2,3})
                {
                    CSGSettings.SphereSplits=subdivision;CSGSettings.HemiSphereMode=hemisphere;
                    Selection.activeGameObject=solid.gameObject;
                    sphere=ScriptableObject.CreateInstance<GeneratorSphere>();sphere.Init();
                    var settings=(GeneratorSphereSettings)typeof(GeneratorSphere).GetField("settings",BindingFlags.Instance|BindingFlags.NonPublic).GetValue(sphere);
                    settings.AddPoint(new Vector3(10,0,0));settings.AddPoint(new Vector3(11,0,0));
                    var generatorType=typeof(GeneratorBase);
                    var mode=generatorType.GetField("editMode",BindingFlags.Instance|BindingFlags.NonPublic);
                    mode.SetValue(sphere,Enum.Parse(mode.FieldType,"EditShape"));
                    generatorType.GetField("brushPosition",BindingFlags.Instance|BindingFlags.NonPublic).SetValue(sphere,new Vector3(10,0,0));
                    generatorType.GetField("gridTangent",BindingFlags.Instance|BindingFlags.NonPublic).SetValue(sphere,Vector3.right);
                    generatorType.GetField("gridBinormal",BindingFlags.Instance|BindingFlags.NonPublic).SetValue(sphere,Vector3.forward);
                    sphere.CurrentCSGOperationType=CSGOperationType.Additive;
                    Require(sphere.UpdateBaseShape(),"Sphere generator failed");UpdateModel();
                    double added=Volume()-10;
                    Require(added>(hemisphere?1:2)&&added<(hemisphere?2.2:4.3),"Sphere generated invalid volume "+added+" splits "+subdivision+" hemi "+hemisphere);
                    sphere.SphereRadius=.5f;UpdateModel();
                    Require(Math.Abs((Volume()-10)*8-added)<1e-4,"Sphere resize changed topology/volume");
                    sphere.Cancel();UnityEngine.Object.DestroyImmediate(sphere);sphere=null;UpdateModel();
                    Require(Math.Abs(Volume()-10)<1e-4,"Sphere Cancel left geometry");
                }
            }
            finally
            {
                if(sphere){sphere.Cancel();UnityEngine.Object.DestroyImmediate(sphere);}
                CSGSettings.SphereSplits=splits;CSGSettings.HemiSphereMode=hemi;
            }
            Require(editorErrors==0,"Sphere/Place logged "+editorErrors+" errors");
        }
        private static void CheckCylinder()
        {
            int sides=CSGSettings.CircleSides;float offset=CSGSettings.CircleOffset;
            bool ends=CSGSettings.CircleSingleSurfaceEnds,recenter=CSGSettings.CircleRecenter,distance=CSGSettings.CircleDistanceToSide;
            GeneratorCylinder cylinder=null;
            try
            {
                CSGSettings.CircleSides=16;CSGSettings.CircleOffset=0;
                CSGSettings.CircleRecenter=false;CSGSettings.CircleDistanceToSide=false;
                foreach(bool singleCap in new[]{true,false})
                {
                    CSGSettings.CircleSingleSurfaceEnds=singleCap;Selection.activeGameObject=solid.gameObject;
                    cylinder=ScriptableObject.CreateInstance<GeneratorCylinder>();cylinder.Init();
                    var settings=(GeneratorCylinderSettings)typeof(GeneratorCylinder).GetField("settings",BindingFlags.Instance|BindingFlags.NonPublic).GetValue(cylinder);
                    settings.AddPoint(new Vector3(10,0,0));settings.AddPoint(new Vector3(11,0,0));
                    var generatorType=typeof(GeneratorBase);var flags=BindingFlags.Instance|BindingFlags.NonPublic;
                    var mode=generatorType.GetField("editMode",flags);mode.SetValue(cylinder,Enum.Parse(mode.FieldType,"ExtrudeShape"));
                    generatorType.GetField("brushPosition",flags).SetValue(cylinder,new Vector3(10,0,0));
                    generatorType.GetField("gridTangent",flags).SetValue(cylinder,Vector3.right);
                    generatorType.GetField("gridBinormal",flags).SetValue(cylinder,Vector3.forward);
                    typeof(GeneratorExtrudedBase).GetField("extrusionPoints",flags).SetValue(cylinder,
                        new[]{new ExtrusionPoint{Position=new Vector3(10,0,0)},new ExtrusionPoint{Position=new Vector3(10,2,0)}});
                    cylinder.CurrentCSGOperationType=CSGOperationType.Additive;
                    Require(cylinder.UpdateBaseShape(),"Cylinder Generate failed");UpdateModel();
                    var brushes=(CSGBrush[])generatorType.GetField("generatedBrushes",flags).GetValue(cylinder);
                    Require(brushes.Length==1,"Convex cylinder became multiple triangular brushes");
                    var mesh=brushes[0].ControlMesh;
                    Require(mesh.Vertices.Length==(singleCap?32:34),"Cylinder cap topology differs");
                    if(singleCap)
                    {
                        int caps=0;
                        foreach(var polygon in mesh.Polygons)
                        {
                            if(polygon.EdgeIndices.Length!=16)continue;
                            Vector3 center=Vector3.zero;
                            foreach(int edge in polygon.EdgeIndices)center+=mesh.Vertices[mesh.Edges[edge].VertexIndex];
                            center/=16;
                            Require(Math.Abs(center.x)<1e-4&&Math.Abs(center.z)<1e-4,"Cylinder cap handle is off center");++caps;
                        }
                        Require(caps==2,"Cylinder lost its two whole caps");
                    }
                    else
                    {
                        for(int i=32;i<34;++i)
                            Require(Math.Abs(mesh.Vertices[i].x)<1e-4&&Math.Abs(mesh.Vertices[i].z)<1e-4,"Cylinder fan vertex is off center");
                    }
                    double expected=16*Math.Sin(2*Math.PI/16); // regular 16-gon, radius 1, height 2
                    Require(Math.Abs(Volume()-10-expected)<1e-4,"Cylinder volume differs");
                    cylinder.Cancel();UnityEngine.Object.DestroyImmediate(cylinder);cylinder=null;UpdateModel();
                    Require(Math.Abs(Volume()-10)<1e-4,"Cylinder Cancel left geometry");
                }
            }
            finally
            {
                if(cylinder){cylinder.Cancel();UnityEngine.Object.DestroyImmediate(cylinder);}
                CSGSettings.CircleSides=sides;CSGSettings.CircleOffset=offset;CSGSettings.CircleSingleSurfaceEnds=ends;
                CSGSettings.CircleRecenter=recenter;CSGSettings.CircleDistanceToSide=distance;
            }
            Require(editorErrors==0,"Cylinder logged "+editorErrors+" errors");
        }
        private static void CheckMaterialDrops()
        {
            var materialField=typeof(SceneDragToolMaterials).GetField("dragMaterials",BindingFlags.Instance|BindingFlags.NonPublic);
            var surfacesField=typeof(SceneDragToolMaterials).GetField("hoverBrushSurfaces",BindingFlags.Instance|BindingFlags.NonPublic);
            var allField=typeof(SceneDragToolMaterials).GetField("selectAllSurfaces",BindingFlags.Instance|BindingFlags.NonPublic);
            var apply=typeof(SceneDragToolMaterials).GetMethod("ApplyMaterial",BindingFlags.Instance|BindingFlags.NonPublic);
            var manager=typeof(SceneDragToolManager);
            var managerFlags=BindingFlags.Static|BindingFlags.NonPublic;
            var original=solid.Shape.TexGens[solid.Shape.Surfaces[0].TexGenIndex].RenderMaterial;
            var view=EditorWindow.GetWindow<SceneView>();
            Require(view,"Material drop needs a SceneView");
            foreach(var material in new[]{MaterialUtility.GetRuntimeMaterial("Metal"),MaterialUtility.GetRuntimeMaterial("Floor")})
            {
                var tool=new SceneDragToolMaterials();
                var surfaces=new[]{new SelectedBrushSurface(solid,0)};
                materialField.SetValue(tool,new List<Material>{material});
                surfacesField.SetValue(tool,surfaces);
                allField.SetValue(tool,true);
                apply.Invoke(tool,new object[]{surfaces});Undo.FlushUndoRecordObjects();UpdateModel();
                foreach(var texgen in solid.Shape.TexGens)Require(texgen.RenderMaterial==material,"Material preview differs");
                manager.GetField("currentDragTool",managerFlags).SetValue(null,tool);
                manager.GetField("currentDragToolActive",managerFlags).SetValue(null,true);
                manager.GetField("draggingInScene",managerFlags).SetValue(null,true);
                SceneDragToolManager.PerformDrop(view);
                Undo.FlushUndoRecordObjects();UpdateModel();
                Require(manager.GetField("currentDragTool",managerFlags).GetValue(null)==null &&
                    !(bool)manager.GetField("draggingInScene",managerFlags).GetValue(null) &&
                    !SceneDragToolManager.IsDraggingObjectInScene && !InternalCSGModelManager.IgnoreMaterials,
                    "Material drop retained the previous drag state");
                foreach(var texgen in solid.Shape.TexGens)Require(texgen.RenderMaterial==material,"Committed material differs");
                Require(Math.Abs(Volume()-10)<1e-4,"Material drop changed geometry");
                bool rendered=false;
                foreach(var renderer in model.GetComponentsInChildren<MeshRenderer>())
                    foreach(var assigned in renderer.sharedMaterials)if(assigned==material)rendered=true;
                Require(rendered,"Generated render mesh did not receive the dropped material");
            }
            Undo.PerformUndo();UpdateModel();
            foreach(var texgen in solid.Shape.TexGens)Require(texgen.RenderMaterial==MaterialUtility.GetRuntimeMaterial("Metal"),"All-face material Undo failed");
            Undo.PerformRedo();UpdateModel();
            foreach(var texgen in solid.Shape.TexGens)Require(texgen.RenderMaterial==MaterialUtility.GetRuntimeMaterial("Floor"),"All-face material Redo failed");
            var cancel=new SceneDragToolMaterials();
            var selected=new[]{new SelectedBrushSurface(solid,0)};
            materialField.SetValue(cancel,new List<Material>{original});surfacesField.SetValue(cancel,selected);
            apply.Invoke(cancel,new object[]{selected});Undo.FlushUndoRecordObjects();
            cancel.BrushDragExited(view);UpdateModel();
            foreach(var texgen in solid.Shape.TexGens)Require(texgen.RenderMaterial==MaterialUtility.GetRuntimeMaterial("Floor"),"Cancelled material drag leaked its preview");
            Require(editorErrors==0,"Material drop logged errors");
        }
        private static void CheckClippingCapacity()
        {
            var original=model;
            var root=new GameObject("Clipping capacity regression");
            try
            {
                model=root.AddComponent<CSGModel>();
                BrushFactory.CreateCubeBrush(root.transform,"Floor",new Vector3(32,1,32));
                var bars=new List<CSGBrush>();
                for(int i=0;i<12;++i)
                {
                    var brush=BrushFactory.CreateCubeBrush(root.transform,"Bar "+i,new Vector3(20,.1f,.2f));
                    brush.transform.localPosition=new Vector3(0,2+i*.25f,0);
                    brush.transform.localRotation=Quaternion.Euler(0,i*15,0);bars.Add(brush);
                }
                UpdateModel();
                Require(Math.Abs(Volume()-1028.8)<.01,"Clipping capacity volume differs");
                bars[0].transform.localPosition=new Vector3(0,8,0);UpdateModel();
                Require(Math.Abs(Volume()-1028.8)<.01,"Clipping capacity move failed");
                var cube=BrushFactory.CreateCubeBrush(root.transform,"New cube",Vector3.one);
                cube.transform.localPosition=new Vector3(0,10,0);UpdateModel();
                Require(Math.Abs(Volume()-1029.8)<.01,"New cube missing after clipping capacity growth");
                float maxY=float.NegativeInfinity;
                foreach(var filter in model.GetComponentsInChildren<MeshFilter>())
                {
                    if(!filter.sharedMesh)continue;
                    var matrix=model.transform.worldToLocalMatrix*filter.transform.localToWorldMatrix;
                    foreach(var vertex in filter.sharedMesh.vertices)
                        maxY=Math.Max(maxY,matrix.MultiplyPoint3x4(vertex).y);
                }
                Require(maxY>10.49f,"Unity rendered mesh kept old geometry");
                if(SystemInfo.graphicsDeviceType!=UnityEngine.Rendering.GraphicsDeviceType.Null)
                {
                    var cameraObject=new GameObject("Capacity cube render probe",typeof(Camera));
                    var camera=cameraObject.GetComponent<Camera>();
                    var target=new RenderTexture(128,128,24);
                    var pixels=new Texture2D(128,128,TextureFormat.RGB24,false);
                    var previousTarget=RenderTexture.active;
                    try
                    {
                        camera.transform.position=new Vector3(0,12,0);
                        camera.transform.rotation=Quaternion.Euler(90,0,0);
                        camera.orthographic=true;camera.orthographicSize=1.5f;
                        // Only the new cube lies within this depth interval.
                        // The floor and all bars are beyond the far plane.
                        camera.nearClipPlane=.1f;camera.farClipPlane=3;
                        camera.clearFlags=CameraClearFlags.SolidColor;camera.backgroundColor=new Color(.1f,.2f,.3f,1);
                        camera.targetTexture=target;camera.Render();RenderTexture.active=target;
                        pixels.ReadPixels(new Rect(0,0,128,128),0,0);pixels.Apply();
                        var colors=pixels.GetPixels32();var background=colors[0];int foreground=0,magenta=0;
                        foreach(var color in colors)
                        {
                            if(Math.Abs(color.r-background.r)>10||Math.Abs(color.g-background.g)>10||Math.Abs(color.b-background.b)>10)++foreground;
                            if(color.r>180&&color.b>180&&color.g<80)++magenta;
                        }
                        File.WriteAllBytes("ClippingCapacityRender.png",pixels.EncodeToPNG());
                        Require(foreground>1000,"New cube is transparent/missing after capacity rebuild");
                        Require(magenta==0,"New cube uses an error shader");
                    }
                    finally
                    {
                        camera.targetTexture=null;RenderTexture.active=previousTarget;target.Release();
                        UnityEngine.Object.DestroyImmediate(pixels);UnityEngine.Object.DestroyImmediate(target);UnityEngine.Object.DestroyImmediate(cameraObject);
                    }
                }
                Require(editorErrors==0,"Capacity scene logged "+editorErrors+" errors");
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(root);model=original;UpdateModel();
            }
        }
        public static void BatchSmoke()
        {
            try
            {
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene,NewSceneMode.Single);
                NativeMethodBindings.RegisterUnityMethods();NativeMethodBindings.RegisterExternalMethods();
                var root=new GameObject("Open RealtimeCSG Model"); model=root.AddComponent<CSGModel>();
                solid=BrushFactory.CreateCubeBrush(root.transform,"Solid",new Vector3(2,2,2));
                cutter=BrushFactory.CreateCubeBrush(root.transform,"Cutter",new Vector3(1,1,4));
                cutter.OperationType=CSGOperationType.Subtractive;
                Selection.activeGameObject=solid.gameObject;
                OpenKernelEntry.OpenEditor();
                // Null-graphics Unity reports GUI window creation errors; count
                // errors in the model/generator lifecycle after opening tools.
                editorErrors=0;Application.logMessageReceived+=CountErrors;
                ready=EditorApplication.timeSinceStartup+.5;deadline=ready+60;step=0;
                EditorApplication.update+=Tick;
            }
            catch(Exception error){Fail(error);}
        }
        private static void Tick()
        {
            try
            {
                if(EditorApplication.timeSinceStartup>deadline)throw new TimeoutException("Original editor timed out at "+step);
                if(EditorApplication.timeSinceStartup<ready)return;
                UpdateModel();
                Require(solid.brushNodeID!=0&&cutter.brushNodeID!=0&&model.modelNodeID!=0,"Original components did not register");
                if(step==0)
                {
                    double volume=Volume();Require(Math.Abs(volume-6)<1e-4,"Initial subtract volume "+volume);
                    Require(model.GetComponentsInChildren<MeshFilter>().Length>0,"Original editor did not create rendered meshes");
                    GeometryWireframe outline;
                    Require(InternalCSGModelManager.External.GetBrushOutline(solid.brushNodeID,out outline)&&outline.vertices.Length==8,"Original outline query failed");
                    var external=InternalCSGModelManager.External;
                    LegacyBrushIntersection picked;
                    Require(external.RayCastIntoBrush(solid.brushNodeID,new Vector3(-3,0,0),new Vector3(3,0,0),Matrix4x4.identity,out picked,true),"Original brush picking failed");
                    LegacyBrushIntersection[] hits;
                    Require(external.RayCastIntoModelMulti(model,new Vector3(-3,0,0),new Vector3(3,0,0),true,out hits)&&hits.Length>0,"Visible CSG picking failed");
                    Vector2 low,high,uv;
                    Matrix4x4 world=Matrix4x4.Translate(new Vector3(2,3,4));
                    Require(external.GetSurfaceMinMaxTexCoords(solid.brushNodeID,picked.surfaceIndex,world,out low,out high),"Surface bounds ABI failed");
                    Require(external.ConvertModelToTextureSpace(solid.brushNodeID,picked.surfaceIndex,world,world.MultiplyPoint3x4(picked.worldIntersection),out uv),"UV matrix-by-value ABI failed");
                    var surface=solid.Shape.Surfaces[picked.surfaceIndex];
                    Vector3 expectedUV=SurfaceUtility.GetLocalToTextureSpaceMatrix(solid.Shape.TexGens[surface.TexGenIndex],surface).MultiplyPoint3x4(picked.worldIntersection);
                    Require(Vector2.Distance(uv,new Vector2(expectedUV.x,expectedUV.y))<1e-4f,"Native UV differs from original C# projection");
                    Undo.IncrementCurrentGroup();Undo.RecordObject(cutter.transform,"Move original cutter");
                    cutter.transform.localPosition=new Vector3(3,0,0);Undo.FlushUndoRecordObjects();
                    ++step;ready=EditorApplication.timeSinceStartup+.3;return;
                }
                if(step==1)
                {
                    double volume=Volume();Require(Math.Abs(volume-8)<1e-4,"Moved cutter volume "+volume);
                    Undo.PerformUndo();++step;ready=EditorApplication.timeSinceStartup+.3;return;
                }
                if(step==2)
                {
                    double volume=Volume();Require(Math.Abs(volume-6)<1e-4,"Undo volume "+volume);
                    // Editing source vertices uses the original ControlMesh and planes.
                    Undo.RecordObject(solid,"Edit original brush vertices");
                    for(int i=0;i<solid.ControlMesh.Vertices.Length;++i)solid.ControlMesh.Vertices[i].x*=1.5f;
                    ControlMeshUtility.CalculatePlanes(solid.ControlMesh,solid.Shape);
                    solid.ControlMesh.SetDirty();
                    ++step;ready=EditorApplication.timeSinceStartup+.3;return;
                }
                double finalVolume=Volume();Require(Math.Abs(finalVolume-10)<1e-4,"Vertex edit volume "+finalVolume);
                CheckMaterialsAndPreview();
                CheckSphereAndPlace();
                CheckPlaceResize();
                CheckDeferredDrag();
                CheckOutputChunks();
                CheckCylinder();
                CheckMaterialDrops();
                CheckClippingCapacity();
                var camera=new GameObject("Preview Camera",typeof(Camera));camera.transform.position=new Vector3(4,3,-5);camera.transform.LookAt(Vector3.zero);
                var light=new GameObject("Preview Light",typeof(Light));light.GetComponent<Light>().type=LightType.Directional;light.transform.rotation=Quaternion.Euler(45,-30,0);
                string output=AssetDatabase.GenerateUniqueAssetPath("Assets/OpenEditorOutput");Directory.CreateDirectory(output);AssetDatabase.Refresh();
                Require(EditorSceneManager.SaveScene(model.gameObject.scene,output+"/OriginalEditor.unity"),"Save scene failed");
                File.WriteAllText("OriginalEditorScene.txt",output+"/OriginalEditor.unity");
                ExportPackage();
                string report="{\"unity\":\""+Application.unityVersion+"\",\"checks\":"+checks+
                    ",\"volume\":"+finalVolume.ToString("R",System.Globalization.CultureInfo.InvariantCulture)+",\"scene\":\""+output+"/OriginalEditor.unity\"}";
                File.WriteAllText("OriginalEditorReport.json",report);Debug.Log("OPENCSG_ORIGINAL_EDITOR_PASS "+report);
                EditorApplication.update-=Tick;EditorApplication.Exit(0);
            }
            catch(Exception error){Fail(error);}
        }
        private static void ExportPackage()
        {
            foreach(string name in new[] {"libRealtimeCSG[1_559].so","librealtimecsg_recovered_geometry.so"})
            {
                var importer=(PluginImporter)AssetImporter.GetAtPath("Assets/RealtimeCSG/Plugins/Editor/External/"+name);
                importer.SetCompatibleWithAnyPlatform(false);importer.SetCompatibleWithEditor(true);
                importer.SetEditorData("OS","Linux");importer.SetEditorData("CPU","x86_64");
                importer.SetCompatibleWithPlatform(BuildTarget.StandaloneWindows,false);importer.SetCompatibleWithPlatform(BuildTarget.StandaloneWindows64,false);
                importer.SetCompatibleWithPlatform(BuildTarget.StandaloneOSX,false);importer.SetCompatibleWithPlatform(BuildTarget.StandaloneLinux64,false);
                importer.SaveAndReimport();
            }
            var assets=new List<string>();
            foreach(string path in AssetDatabase.GetAllAssetPaths())
                if(path.StartsWith("Assets/RealtimeCSG/",StringComparison.Ordinal)&&!AssetDatabase.IsValidFolder(path)&&!path.EndsWith("/OriginalEditorSmoke.cs",StringComparison.Ordinal))assets.Add(path);
            AssetDatabase.ExportPackage(assets.ToArray(),"OpenCSG-OriginalEditor.unitypackage",ExportPackageOptions.Default);
        }
        public static void ReloadSmoke()
        {
            try
            {
                EditorSceneManager.OpenScene(File.ReadAllText("OriginalEditorScene.txt").Trim());
                model=UnityEngine.Object.FindObjectOfType<CSGModel>();
                NativeMethodBindings.RegisterUnityMethods();NativeMethodBindings.RegisterExternalMethods();UpdateModel();
                Require(model&&model.GetComponentsInChildren<CSGBrush>().Length==2,"Original scene lost brush sources");
                Require(Math.Abs(Volume()-10)<1e-4,"Original scene did not restore geometry");
                File.WriteAllText("OriginalEditorReloadReport.json","{\"reopened\":true,\"volume\":10}");
                Debug.Log("OPENCSG_ORIGINAL_EDITOR_RELOAD_PASS");EditorApplication.Exit(0);
            }
            catch(Exception error){Fail(error);}
        }
        public static void RenderSmoke()
        {
            try
            {
                EditorSceneManager.OpenScene(File.ReadAllText("OriginalEditorScene.txt").Trim());
                model=UnityEngine.Object.FindObjectOfType<CSGModel>();
                NativeMethodBindings.RegisterUnityMethods();NativeMethodBindings.RegisterExternalMethods();UpdateModel();
                Require(SystemInfo.graphicsDeviceType!=UnityEngine.Rendering.GraphicsDeviceType.Null,"Render test needs graphics");
                var camera=GameObject.Find("Preview Camera").GetComponent<Camera>();
                camera.clearFlags=CameraClearFlags.SolidColor;camera.backgroundColor=new Color(.1f,.2f,.3f,1);
                var target=new RenderTexture(640,480,24);camera.targetTexture=target;camera.Render();
                RenderTexture.active=target;var pixels=new Texture2D(640,480,TextureFormat.RGB24,false);
                pixels.ReadPixels(new Rect(0,0,640,480),0,0);pixels.Apply();
                int magenta=0,foreground=0;
                var renderedPixels=pixels.GetPixels32();var background=renderedPixels[0];
                foreach(var pixel in renderedPixels)
                {
                    if(pixel.r>180&&pixel.b>180&&pixel.g<80)++magenta;
                    if(Math.Abs(pixel.r-background.r)>10||Math.Abs(pixel.g-background.g)>10||Math.Abs(pixel.b-background.b)>10)++foreground;
                }
                File.WriteAllBytes("OriginalEditorRender.png",pixels.EncodeToPNG());
                Require(magenta==0,"Rendered mesh has "+magenta+" magenta error-shader pixels");
                Require(foreground>1000,"Rendered mesh is missing/transparent");
                File.WriteAllText("OriginalEditorRenderReport.json","{\"magentaPixels\":"+magenta+",\"foregroundPixels\":"+foreground+"}");
                camera.targetTexture=null;RenderTexture.active=null;target.Release();
                Debug.Log("OPENCSG_ORIGINAL_EDITOR_RENDER_PASS");EditorApplication.Exit(0);
            }
            catch(Exception error){Fail(error);}
        }
        private static void Fail(Exception error){EditorApplication.update-=Tick;Debug.LogException(error);EditorApplication.Exit(1);}
    }
}
#endif
