#include "EISightDiagnostics.h"
#include "EIFormats_sight_graph.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AISense_Sight.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace EISightDiagnostics {
TSharedPtr<FJsonObject> Capture(UWorld* World) {
 check(IsInGameThread());
 auto Result=MakeShared<FJsonObject>();
 Result->SetStringField(TEXT("scope"),TEXT("Read-only query population after timing; no processed-count or visibility-cost inference"));
 Result->SetBoolField(TEXT("world_valid"),World!=nullptr);
 TArray<TSharedPtr<FJsonValue>> Senses;
 if(World)for(TObjectIterator<UAISense_Sight> It;It;++It){
  UAISense_Sight* Sense=*It;
  auto* Owner=Sense->GetTypedOuter<UAIPerceptionSystem>();
  if(Sense->HasAnyFlags(RF_ClassDefaultObject) || !Owner || Owner->GetWorld()!=World)continue;
  auto Row=MakeShared<FJsonObject>();
  Row->SetStringField(TEXT("sense"),Sense->GetPathName());
  Row->SetNumberField(TEXT("targets"),Sense->ObservedTargets.Num());
  Row->SetNumberField(TEXT("digested_listeners"),Sense->DigestedProperties.Num());
  using namespace ei::sight_graph;
  std::vector<Query> Queries;
  auto Read=[&](const TArray<FAISightQuery>& Source,List Kind){
   for(const auto& Q:Source){
    const auto* Target=Sense->ObservedTargets.Find(Q.TargetId);
    Queries.push_back({Q.ObserverId.Index,uint32(Q.TargetId),Kind,
     Kind==List::Pending?0:GFrameCounter-Q.FrameInfo.LastProcessedFrameNumber,
     Sense->DigestedProperties.Contains(Q.ObserverId),Target && Target->Target.IsValid()});
   }
  };
  Read(Sense->SightQueriesInRange,List::InRange);
  Read(Sense->SightQueriesOutOfRange,List::OutOfRange);
  Read(Sense->SightQueriesPending,List::Pending);
  const auto Stats=summarize(Queries);
  Row->SetNumberField(TEXT("in_range"),Stats.lists[0]);Row->SetNumberField(TEXT("out_of_range"),Stats.lists[1]);Row->SetNumberField(TEXT("pending"),Stats.lists[2]);
  Row->SetNumberField(TEXT("unique_pairs"),Stats.uniquePairs);Row->SetNumberField(TEXT("duplicate_rows"),Stats.duplicateRows);
  Row->SetNumberField(TEXT("repeated_pairs"),Stats.repeatedPairs);Row->SetNumberField(TEXT("cross_list_pairs"),Stats.crossListPairs);
  Row->SetNumberField(TEXT("missing_listener_digest_rows"),Stats.missingListeners);Row->SetNumberField(TEXT("missing_or_invalid_target_rows"),Stats.missingTargets);
  Row->SetNumberField(TEXT("aged_rows"),Stats.agedRows);Row->SetNumberField(TEXT("max_age_frames"),Stats.maxAge);Row->SetNumberField(TEXT("total_age_frames"),Stats.totalAge);
  auto Budget=MakeShared<FJsonObject>();
  for(const TCHAR* Name:{TEXT("MaxTracesPerTick"),TEXT("MaxAsyncTracesPerTick"),TEXT("MinQueriesPerTimeSliceCheck")}){
   if(const auto* Property=FindFProperty<FIntProperty>(Sense->GetClass(),Name))Budget->SetNumberField(Name,Property->GetPropertyValue_InContainer(Sense));
  }
  if(const auto* Property=FindFProperty<FDoubleProperty>(Sense->GetClass(),TEXT("MaxTimeSlicePerTick")))Budget->SetNumberField(TEXT("MaxTimeSlicePerTick"),Property->GetPropertyValue_InContainer(Sense));
  Row->SetObjectField(TEXT("effective_budget"),Budget);
  Senses.Add(MakeShared<FJsonValueObject>(Row));
 }
 Result->SetArrayField(TEXT("senses"),Senses);return Result;
}
}
