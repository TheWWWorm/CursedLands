#pragma once
#include "EIFormats_scenery.h"
#include "EIFormats_leaves.h"
#include "EIFormats_water.h"
#include "Components/InstancedStaticMeshComponent.h"
#include <tuple>

class UMaterialInstanceDynamic;

// Descriptors retain immutable model owners through FEIMapData::Models. No
// merged CPU vertex arrays are retained solely to make a future move possible.
struct FEISceneryPart
{
    ei::PlacedPart Part;
    int64 Nid=0;
    UMaterialInstanceDynamic* Material=nullptr;
    ei::scenery::Bounds Bounds;
    bool bSways=false,bCacheOnly=false;
    float Stiffness=0;
    // CL-174 (object_water.gd): 1 the stst101 fountain's stone, 2 its pool00 basin water (ei::water::splitBasin).
    uint8 Basin=0;
    TWeakObjectPtr<UInstancedStaticMeshComponent> InitialInstances;
    FPrimitiveInstanceId InitialId;
};
struct FEISceneryDynamic
{
    TWeakObjectPtr<UStaticMeshComponent> Component;
};
struct FEISceneryObject
{
    std::string Kind,Template;
    ei::Quat Rotation;
    ei::Vec3 Current;
    bool bRemoved=false,bPromoted=false,bCacheOnly=false;
    int32 FadeId=-1;  // cam_see_through: its number in the vertex colours
    std::vector<int32> Parts,Chunks;
    std::vector<FEISceneryDynamic> Dynamic;
};
struct FEISceneryChunk
{
    std::vector<int32> Parts;
    UMaterialInstanceDynamic* Material=nullptr;
    bool bNoFootprint=false;
    TWeakObjectPtr<UStaticMeshComponent> Component;
    // The port's own leaves of its parts (ei::leaves) instead of their figures: no collision, grown again on a rebuild.
    bool bLeaves=false;
};
// The map's leaf rules: what a rebuilt leaf chunk grows again, the same.
struct FEILeafRules
{
    bool bOn=false;
    ei::leaves::Shape Shape;
    float Keep=1;
};
struct FEISceneryBindings
{
    std::vector<int64_t> RecordKeys;
    std::vector<FEISceneryPart> Parts;
    std::map<int64,FEISceneryObject> Objects;
    std::vector<FEISceneryChunk> Chunks;
    FEILeafRules Leaves;
    ei::scenery::CoverLayers Cover;
    std::map<std::tuple<const ei::Fig*,uint32,uint32,uint32>,std::shared_ptr<const ei::FigMesh>> RuntimeMeshes;
    std::map<std::tuple<const ei::Fig*,uint32,uint32,uint32>,std::shared_ptr<const ei::water::BasinSplit>> BasinMeshes;
};
