// Included after EIMapActor.cpp's private map data and original load path.
#include "EIAmbientLife.h"
#include "EIGrass.h"
#include "TextureResource.h"

namespace {
ei::Vec3 SceneryOrigin(const ei::Terrain& Terrain,const ei::Vec3& Relative)
{
    return {Relative.x,Relative.y,Terrain.heightAt(Relative.x,Relative.y)+Relative.z};
}
bool ScenerySame(const ei::Vec3& A,const ei::Vec3& B){return A.x==B.x && A.y==B.y && A.z==B.z;}
const ei::FigMesh& SceneryPartMesh(FEISceneryBindings& Scene,const FEISceneryPart& Part)
{
    uint32 X,Y,Z;FMemory::Memcpy(&X,&Part.Part.complexion.x,4);FMemory::Memcpy(&Y,&Part.Part.complexion.y,4);FMemory::Memcpy(&Z,&Part.Part.complexion.z,4);
    const auto Key=std::make_tuple(Part.Part.fig,X,Y,Z);auto Found=Scene.RuntimeMeshes.find(Key);
    if(Found==Scene.RuntimeMeshes.end())
    {
        auto Mesh=std::make_shared<ei::FigMesh>(ei::fig::build(*Part.Part.fig,Part.Part.complexion,EIRenderLighting::FigureZeroNormal()));
        ei::gfx::alignNormals(Mesh->positions,Mesh->normals,Mesh->indices);Found=Scene.RuntimeMeshes.emplace(Key,std::move(Mesh)).first;
    }
    if(!Part.Basin)return *Found->second;
    // CL-174: a fountain's stone or basin water half, split as at the first build.
    auto Split=Scene.BasinMeshes.find(Key);
    if(Split==Scene.BasinMeshes.end())Split=Scene.BasinMeshes.emplace(Key,std::make_shared<ei::water::BasinSplit>(ei::water::splitBasin(*Found->second))).first;
    return Part.Basin==2?Split->second->water:Split->second->stone;
}
bool SceneryNoFootprint(const std::string& Part){return Part.rfind("crown",0)==0 || Part.rfind("empty",0)==0;}
// CL-529: a "BASE*" floor part takes the ground marks (its own component, as in the first build).
bool SceneryFloorPart(const std::string& Part){return !SceneryNoFootprint(Part) && Part.rfind("base",0)==0;}
}

int32 AEIMapActor::RegisterSceneryPart(const ei::PlacedPart& Part,UMaterialInstanceDynamic* Material,bool bSways,float Stiffness,const ei::scenery::Bounds& Bounds,bool bCacheOnly)
{
    if(Part.object>=0 && size_t(Part.object)<Data->Mob.objects.size())return RegisterSceneryPart(Part,Data->Mob.objects[size_t(Part.object)],Material,bSways,Stiffness,Bounds,Data->Scenery.RecordKeys[size_t(Part.object)],bCacheOnly);
    // Factories also supply unowned render parts (object == -1). They keep
    // their static geometry/boxes and are never selected by a public NID.
    ei::MobObject Unowned;Unowned.kind="OBJECT";Unowned.templ=Part.templ;Unowned.position=Part.objectPosition;
    return RegisterSceneryPart(Part,Unowned,Material,bSways,Stiffness,Bounds,MIN_int64,bCacheOnly);
}

int32 AEIMapActor::RegisterSceneryPart(const ei::PlacedPart& Part,const ei::MobObject& Record,UMaterialInstanceDynamic* Material,bool bSways,float Stiffness,const ei::scenery::Bounds& Bounds,int64 Key,bool bCacheOnly)
{
    auto [Found,Inserted]=Data->Scenery.Objects.try_emplace(Key);auto& Object=Found->second;
    if(Inserted){Object.Kind=Record.kind;Object.Template=Record.templ;Object.Rotation=Record.rotation;Object.Current=Record.position;Object.bCacheOnly=bCacheOnly;
        if(Key!=MIN_int64 && !bCacheOnly && !bPlacingAddedMob && SeeThroughNextId<65535)Object.FadeId=SeeThroughNextId++;}
    const int32 Index=int32(Data->Scenery.Parts.size());Object.Parts.push_back(Index);
    FEISceneryPart Entry;Entry.Part=Part;Entry.Nid=Key;Entry.Material=Material;Entry.bSways=bSways;Entry.Stiffness=Stiffness;Entry.bCacheOnly=bCacheOnly;
    Entry.Bounds=Bounds;Data->Scenery.Parts.push_back(std::move(Entry));return Index;
}

void AEIMapActor::UploadSceneryCover()
{
    auto& Coverage=Data->Scenery.Cover;const auto& Values=Coverage.values();
    if(CoverHeights.size()!=Values.size())CoverHeights.assign(Values.size(),ei::surface::Uncovered);
    std::vector<size_t> Changed;
    for(size_t Cell:Coverage.dirtyCells())if(CoverHeights[Cell]!=Values[Cell]){CoverHeights[Cell]=Values[Cell];Changed.push_back(Cell);}
    Coverage.clearDirty();
    if(Changed.empty() || !SceneryCoverTexture || CoverWidth<=0)return;
    // Keep the texture resource and upload only changed contiguous row runs.
    // In a NullRHI fixture the CPU cover still updates without GPU allocation.
    if(GUsingNullRHI || !SceneryCoverTexture->GetResource() || !SceneryCoverTexture->GetResource()->GetTexture2DResource())return;
    struct FRun {size_t First;uint32 Count;};std::vector<FRun> Runs;
    for(size_t Cell:Changed){if(!Runs.empty() && Runs.back().First+Runs.back().Count==Cell && Runs.back().First/size_t(CoverWidth)==Cell/size_t(CoverWidth))++Runs.back().Count;else Runs.push_back({Cell,1});}
    uint32 Width=0;for(const auto& Run:Runs)Width=FMath::Max(Width,Run.Count);
    const uint32 Pitch=Width*4*sizeof(float);auto Bytes=new uint8[size_t(Pitch)*Runs.size()];auto Regions=new FUpdateTextureRegion2D[Runs.size()];
    for(size_t I=0;I<Runs.size();++I)
    {
        const auto& Run=Runs[I];Regions[I]=FUpdateTextureRegion2D(uint32(Run.First%size_t(CoverWidth)),uint32(Run.First/size_t(CoverWidth)),0,uint32(I),Run.Count,1);
        for(uint32 X=0;X<Run.Count;++X){const float Pixel[4]={CoverHeights[Run.First+X],0,0,0};FMemory::Memcpy(Bytes+I*Pitch+X*sizeof(Pixel),Pixel,sizeof(Pixel));}
    }
    SceneryCoverTexture->UpdateTextureRegions(0,uint32(Runs.size()),Regions,Pitch,4*sizeof(float),Bytes,[](uint8* Pixels,const FUpdateTextureRegion2D* Rectangles){delete[] Pixels;delete[] Rectangles;});
    Stats.Add(TEXT("scenery_cover_uploads"),Stats.FindRef(TEXT("scenery_cover_uploads"))+1);Stats.Add(TEXT("scenery_cover_texels"),Stats.FindRef(TEXT("scenery_cover_texels"))+Changed.size());
}

bool AEIMapActor::ScriptObjectBounds(int64 Nid, ei::Vec3& Local, ei::Vec3& Centre) const
{
    if (!Data) return false;
    const auto& Scene = Data->Scenery;
    const auto Found = Scene.Objects.find(Nid);
    if (Found == Scene.Objects.end() || Found->second.bRemoved) return false;
    Local = Found->second.Current;
    ei::scenery::Bounds Bounds;
    for (int32 Index : Found->second.Parts)
    {
        const auto& Part = Scene.Parts[size_t(Index)].Part;
        if (!Part.fig) continue;
        const auto Box = ei::sight::figBox(*Part.fig,Part.complexion);
        if (Box.valid) ei::scenery::includePart(Bounds,Part.partOffset,Box.centre,Box.min,Box.max);
    }
    Centre = ei::scenery::centreOf(Bounds);
    return true;
}

void AEIMapActor::RefreshSceneryCaches(int64 Nid)
{
    auto Found=Data->Scenery.Objects.find(Nid);if(Found==Data->Scenery.Objects.end())return;const auto& Object=Found->second;
    AmbientScenery.eraseObject(Nid);CrownSpans.eraseObject(Nid);Data->Scenery.Cover.erase(Nid);
    if(Object.bRemoved)return;
    const auto Origin=SceneryOrigin(*Data->Terrain,Object.Current);bool bLeaf=false,bCrown=false;
    std::vector<ei::sight::PartBox> Boxes;
    const auto Ground=[this](float X,float Y){return Data->Terrain->heightAt(X,Y);};
    for(int32 Index:Object.Parts)
    {
        const auto& Info=Data->Scenery.Parts[size_t(Index)];const auto Part=ei::scenery::placedAt(Info.Part,Origin);
        if(!Info.bCacheOnly)
        {
            if(Info.Bounds.valid && !(Part.templ.size()>=2 && (Part.templ[0]|32)=='e' && (Part.templ[1]|32)=='f'))AmbientScenery.addBox(Nid,Part.position,Part.rotation,Info.Bounds.low,Info.Bounds.high);
            if(!bLeaf && Info.bSways && ei::ambient::broadleaf(Part.templ)){AmbientScenery.addTree(Nid,{Part.objectPosition.x,Part.objectPosition.y});bLeaf=true;}
            const bool bIsCrown=Part.part.rfind("crown",0)==0;
            const auto Box=Part.part.rfind("empty",0)==0 ? ei::sight::Box() : ei::sight::figBox(*Part.fig,Part.complexion);
            if(Box.valid){const ei::Vec3 O{Part.partOffset.x+Box.centre.x,Part.partOffset.y+Box.centre.y,Part.partOffset.z+Box.centre.z};Boxes.push_back({{O.x+Box.min.x,O.y+Box.min.y,O.z+Box.min.z},{O.x+Box.max.x,O.y+Box.max.y,O.z+Box.max.z},bIsCrown?ei::sight::KindCrown:ei::sight::KindSolid});bCrown=bCrown||bIsCrown;}
        }
        if(CoverWidth>0 && ei::surface::coverCandidate(Object.Kind,Object.Template))
        {
            const auto& Mesh=SceneryPartMesh(Data->Scenery,Info);
            const auto At=[&](uint32 I){const auto V=ei::rotate(Part.rotation,Mesh.positions[I]);return ei::Vec3{V.x+Part.position.x,V.y+Part.position.y,V.z+Part.position.z};};
            for(size_t I=0;I+2<Mesh.indices.size();I+=3)ei::surface::rasterizeCoverSamples(At(Mesh.indices[I]),At(Mesh.indices[I+1]),At(Mesh.indices[I+2]),CoverWidth,Data->Terrain->sectorsY*32,Ground,[&](size_t Cell,float H){Data->Scenery.Cover.put(Nid,Cell,H);});
        }
    }
    if(bCrown && !Object.Parts.empty())CrownSpans.addObject(Nid,Boxes,Object.Rotation,Origin);
}

bool AEIMapActor::ApplySceneryChanges(const std::vector<ei::navheight::ObjectChange>& Changes)
{
    if(!Data)return true;const double Start=FPlatformTime::Seconds();auto& Scene=Data->Scenery;
    struct FTarget {ei::Vec3 Relative;bool bRemoved;};std::map<int64,FTarget> Targets;
    for(const auto& Change:Changes)if(const auto Found=Scene.Objects.find(Change.nid);Found!=Scene.Objects.end())
    {
        auto [At,Inserted]=Targets.try_emplace(Change.nid,FTarget{Found->second.Current,Found->second.bRemoved});
        if(Change.position)At->second.Relative=*Change.position;At->second.bRemoved=Change.removed;
    }
    for(auto It=Targets.begin();It!=Targets.end();)if(ScenerySame(Scene.Objects.at(It->first).Current,It->second.Relative) && Scene.Objects.at(It->first).bRemoved==It->second.bRemoved)It=Targets.erase(It);else ++It;
    if(Targets.empty())return true;
    struct FReady {int32 Chunk;UMaterialInstanceDynamic* Material;bool bNoFootprint;UStaticMesh* Mesh;bool bFloor=false;};
    std::vector<FReady> Replacements;std::map<int64,std::vector<FReady>> Promoted;std::set<int32> Chunks;
    #if WITH_DEV_AUTOMATION_TESTS
    bool bInjectedFailure=false;
#endif
    auto BuildFailure=[&](const TCHAR* Kind,int64 Id)
    {
#if WITH_DEV_AUTOMATION_TESTS
        if(bInjectedFailure){Stats.Add(TEXT("scenery_injected_build_failures"),Stats.FindRef(TEXT("scenery_injected_build_failures"))+1);return false;}
#endif
        UE_LOG(LogEIMap,Error,TEXT("Scenery %s build failed for %lld"),Kind,Id);return false;
    };
    auto MakeMesh=[&](const ei::scenery::Geometry& Geometry,UMaterialInstanceDynamic* Material,bool bCollide=true)
    {
        if(Geometry.Mesh.indices.empty())return static_cast<UStaticMesh*>(nullptr);
        if(!bCollide)return BuildLeafMesh(this,Geometry,Material);
#if WITH_DEV_AUTOMATION_TESTS
        if(RejectSceneryBuildCountdownForTest>0 && --RejectSceneryBuildCountdownForTest==0){bInjectedFailure=true;return static_cast<UStaticMesh*>(nullptr);}
#endif
        EIUnreal::FMeshInput Input;Input.Positions=&Geometry.Mesh.positions;Input.Normals=&Geometry.Mesh.normals;Input.UV=&Geometry.Mesh.uv;Input.Indices=&Geometry.Mesh.indices;
        if(!Geometry.Root.empty()){Input.UV1=&Geometry.Root;Input.UV2=&Geometry.Height;}Input.UV3=&Geometry.Contact;
        if(Geometry.Object.size()==Geometry.Mesh.positions.size()){Input.Colors=&Geometry.Object;Input.bColorBytes=true;}
        return EIUnreal::BuildMesh(this,Input,Material,bCollision && bCollide);
    };
    for(const auto& Pair:Targets)
    {
        const auto& Object=Scene.Objects.at(Pair.first);if(Object.bCacheOnly)continue;
        if(!Object.bPromoted)Chunks.insert(Object.Chunks.begin(),Object.Chunks.end());
        bool bSwaying=false;for(int32 Index:Object.Parts)bSwaying=bSwaying||Scene.Parts[size_t(Index)].bSways;
        if(Pair.second.bRemoved || (Object.bPromoted && !Object.bRemoved && !bSwaying))continue;
        std::map<std::tuple<UMaterialInstanceDynamic*,bool,bool>,ei::scenery::Geometry> Groups;
        const auto TargetOrigin=SceneryOrigin(*Data->Terrain,Pair.second.Relative);
        for(int32 Index:Object.Parts){const auto& Info=Scene.Parts[size_t(Index)];if(Info.bCacheOnly)continue;auto& Into=Groups[{Info.Material,SceneryNoFootprint(Info.Part.part),SceneryFloorPart(Info.Part.part)}];ei::scenery::append(Into,SceneryPartMesh(Scene,Info),ei::scenery::localAt(Info.Part,TargetOrigin),Info.bSways,Info.Stiffness,bGroundContact);ei::scenery::markObject(Into,Object.FadeId);}
        for(const auto& Group:Groups){auto Mesh=MakeMesh(Group.second,std::get<0>(Group.first));if(!Mesh && !Group.second.Mesh.indices.empty()){return BuildFailure(TEXT("promotion"),Pair.first);}Promoted[Pair.first].push_back({INDEX_NONE,std::get<0>(Group.first),std::get<1>(Group.first),Mesh,std::get<2>(Group.first)});}
    }
    std::map<std::string,ei::Image> LeafImages;
    for(int32 ChunkIndex:Chunks)
    {
        const auto& Chunk=Scene.Chunks[size_t(ChunkIndex)];ei::scenery::Geometry Geometry;
        for(int32 Index:Chunk.Parts){const auto& Info=Scene.Parts[size_t(Index)];if(Scene.Objects.at(Info.Nid).bPromoted || Targets.count(Info.Nid))continue;
            // A leaf chunk grows the leaves of the trees that stay; a tree that moves keeps its cards only.
            if(Chunk.bLeaves){const auto Leaves=ei::leaves::thin(SceneryLeavesGrown(Data->Game,Scene.Leaves.Shape,Info.Part,LeafImages),Scene.Leaves.Keep,ei::leaves::seedFor(Info.Part.templ,Info.Part.part));if(Leaves.positions.empty())continue;ei::scenery::append(Geometry,Leaves,Info.Part,true,Info.Stiffness,bGroundContact);}
            else ei::scenery::append(Geometry,SceneryPartMesh(Scene,Info),Info.Part,Info.bSways,Info.Stiffness,bGroundContact);
            ei::scenery::markObject(Geometry,Scene.Objects.at(Info.Nid).FadeId);}
        auto Mesh=MakeMesh(Geometry,Chunk.Material,!Chunk.bLeaves);
        if(Chunk.bLeaves){Stats.Add(TEXT("scenery_leaf_chunks_rebuilt"),Stats.FindRef(TEXT("scenery_leaf_chunks_rebuilt"))+1);Stats.Add(TEXT("scenery_leaves_regrown"),double(Geometry.Mesh.positions.size()/ei::leaves::VerticesPerLeaf));}if(!Mesh && !Geometry.Mesh.indices.empty()){return BuildFailure(TEXT("chunk"),ChunkIndex);}
        Replacements.push_back({ChunkIndex,Chunk.Material,Chunk.bNoFootprint,Mesh});
    }
    // A moved object's chunks and boxes change: the fades start over from them. Only here, once something moves and
    // every mesh is built: an unchanged position or a rejected build left the shown fades cleared and the camera's
    // boxes to be rebuilt for the whole zone (AUD-b1f63f4).
    if(!SeeThroughCurrent.IsEmpty())SeeThroughClear();
    bSeeThroughBuilt=false;
    // Commit after every required cooked mesh has been prepared. Unaffected
    // source chunks and all their static draw/raytracing instances stay intact.
    auto Release=[this](UStaticMeshComponent* Component)
    {
        if(!Component)return;auto Old=Component->GetStaticMesh();SightPass.RemoveAll([Component](const auto& Value){return Value.Get()==Component;});
        RemoveInstanceComponent(Component);Component->DestroyComponent();if(Old)Meshes.Remove(Old);
    };
    for(const auto& Ready:Replacements)
    {
        auto& Chunk=Scene.Chunks[size_t(Ready.Chunk)];if(auto Component=Chunk.Component.Get())
        {
            auto Old=Component->GetStaticMesh();if(Ready.Mesh)Meshes.Add(Ready.Mesh);
            // Registered static components reject SetStaticMesh after BeginPlay.
            // Keep static mobility and replace only the touched chunk state.
            Component->UnregisterComponent();Component->SetStaticMesh(Ready.Mesh);Component->RegisterComponent();if(Old)Meshes.Remove(Old);
        }
    }
    TArray<FBox2D> Dirty;
    auto BoundsAt=[&](const FEISceneryObject& Object,const ei::Vec3& Relative)
    {
        FBox2D Bounds(ForceInit);const auto Origin=SceneryOrigin(*Data->Terrain,Relative);const float Reach=ei::grass::SceneryRadius+ei::grass::Pressure::Push;  // the grass's clearance (CL-587)
        for(int32 Index:Object.Parts){const auto& Info=Scene.Parts[size_t(Index)];if(!Info.Bounds.valid)continue;const auto Part=ei::scenery::placedAt(Info.Part,Origin);
            for(int32 Corner=0;Corner<8;++Corner){const auto P=ei::rotate(Part.rotation,{Corner&1?Info.Bounds.high.x:Info.Bounds.low.x,Corner&2?Info.Bounds.high.y:Info.Bounds.low.y,Corner&4?Info.Bounds.high.z:Info.Bounds.low.z});Bounds+=FVector2D(P.x+Part.position.x,P.y+Part.position.y);}}
        if(Bounds.bIsValid)Dirty.Add(Bounds.ExpandBy(Reach));
    };
    for(const auto& Pair:Targets)
    {
        auto& Object=Scene.Objects.at(Pair.first);if(!Object.bRemoved)BoundsAt(Object,Object.Current);
        const auto Origin=SceneryOrigin(*Data->Terrain,Pair.second.Relative);
        if(Object.bCacheOnly)
        {
            if(auto Lever=FindLever(Pair.first))
            {
                if(Pair.second.bRemoved){Levers.Remove(Pair.first);Lever->Destroy();}
                else Lever->SetActorLocation(EIUnreal::PosD(Origin),false,nullptr,ETeleportType::TeleportPhysics);
            }
        }
        else
        {
            if(!Object.bPromoted)for(int32 Index:Object.Parts){auto& Info=Scene.Parts[size_t(Index)];if(auto Instances=Info.InitialInstances.Get()){if(Instances->IsValidId(Info.InitialId))Instances->RemoveInstanceById(Info.InitialId);Info.InitialInstances.Reset();}}
            const auto New=Promoted.find(Pair.first);
            if(Pair.second.bRemoved || New!=Promoted.end())
            {
                for(const auto& Binding:Object.Dynamic)Release(Binding.Component.Get());Object.Dynamic.clear();
                if(New!=Promoted.end())for(const auto& Ready:New->second)if(Ready.Mesh)
                {
                    Meshes.Add(Ready.Mesh);auto Component=NewObject<UStaticMeshComponent>(this);Component->SetMobility(EComponentMobility::Movable);Component->SetStaticMesh(Ready.Mesh);Component->SetMaterial(0,Ready.Material);Component->bReceivesDecals=Ready.bFloor;
                    if(bCollision){Component->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);if(Ready.bNoFootprint){Component->SetCanEverAffectNavigation(false);Component->SetCollisionResponseToChannel(ECC_Pawn,ECR_Ignore);SightPass.Add(Component);}}
                    else Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    Component->SetupAttachment(RootComponent);Component->SetRelativeLocation(EIUnreal::PosD(Origin));Component->RegisterComponent();AddInstanceComponent(Component);Object.Dynamic.push_back({Component});
                }
            }
            else for(const auto& Binding:Object.Dynamic)if(auto Component=Binding.Component.Get())
            {
                Component->SetMobility(EComponentMobility::Movable);Component->SetRelativeLocation(EIUnreal::PosD(Origin),false,nullptr,ETeleportType::TeleportPhysics);
                Stats.Add(TEXT("scenery_transform_updates"),Stats.FindRef(TEXT("scenery_transform_updates"))+1);
            }
            Object.bPromoted=true;
        }
        Object.Current=Pair.second.Relative;Object.bRemoved=Pair.second.bRemoved;
        if(Object.bCacheOnly && !Object.bRemoved && !FindLever(Pair.first)){SpawnLevers();if(auto Lever=FindLever(Pair.first))Lever->SetActorLocation(EIUnreal::PosD(Origin),false,nullptr,ETeleportType::TeleportPhysics);}
        if(!Object.bRemoved)BoundsAt(Object,Object.Current);
        RefreshSceneryCaches(Pair.first);
        PlaceTorch(Pair.first);  // AUD-99f648e: its fire light, halo, flame and haze go with a torch
    }
    UploadSceneryCover();NotifySceneryChanged(Dirty);
    Stats.Add(TEXT("scenery_mutations"),Stats.FindRef(TEXT("scenery_mutations"))+Targets.size());Stats.Add(TEXT("scenery_chunk_rebuilds"),Stats.FindRef(TEXT("scenery_chunk_rebuilds"))+Replacements.size());
    double Builds=0;for(const auto& Pair:Promoted)Builds+=Pair.second.size();Stats.Add(TEXT("scenery_dynamic_builds"),Stats.FindRef(TEXT("scenery_dynamic_builds"))+Builds);
    const double Elapsed=Ms(Start);Stats.Add(TEXT("scenery_mutation_ms"),Stats.FindRef(TEXT("scenery_mutation_ms"))+Elapsed);Stats.Add(TEXT("scenery_mutation_max_ms"),FMath::Max(Stats.FindRef(TEXT("scenery_mutation_max_ms")),Elapsed));
    Stats.Add(TEXT("ambient_boxes"),double(AmbientScenery.boxes()));Stats.Add(TEXT("ambient_trees"),double(AmbientScenery.trees()));Stats.Add(TEXT("sight_crown_objects"),double(CrownSpans.objects()));Stats.Add(TEXT("sight_crown_cells"),double(CrownSpans.cells()));
    return true;
}

void AEIMapActor::NotifySceneryChanged(const TArray<FBox2D>& Bounds)
{
    if(Bounds.IsEmpty())return;
    for(TActorIterator<AEIGrass> It(GetWorld());It;++It)It->SceneryChanged(this,Bounds);
    for(TActorIterator<AEIAmbientLife> It(GetWorld());It;++It)It->SceneryChanged(this,Bounds);
    if(IsValid(GroundVolume) && GroundVolume->VirtualTextureComponent)for(const auto& Box:Bounds)
    {
        const double Height=Data->Terrain->maxAltitude;
        const FBox LocalBox(FVector(Box.Min.X*100,-Box.Max.Y*100,-Height*100),FVector(Box.Max.X*100,-Box.Min.Y*100,Height*200));
        const FBox WorldBox=LocalBox.TransformBy(GetActorTransform());
        GroundVolume->VirtualTextureComponent->Invalidate(FBoxSphereBounds(WorldBox));
    }
}
