/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/PAGScene.h"
#include "base/utils/Log.h"
#include "pagx/DataBindRuntime.h"
#include "pagx/DataContext.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGComposition.h"
#include "pagx/PAGImage.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGStateMachine.h"
#include "pagx/PAGStateMachineRegion.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGXChannelValidation.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PropertyData.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/nodes/ViewModelProperty.h"
#include "pagx/runtime/Drawable.h"
#include "pagx/tgfx.h"
#include "pagx/types/Matrix.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImportFormat.h"
#include "pagx/utils/OutputView.h"
#include "pagx/utils/RasterUtils.h"
#include "renderer/LayerBuilder.h"
#include "renderer/TextHolder.h"
#include "renderer/ToTGFX.h"
#include "rendering/gpu/Devices.h"
#include "tgfx/layers/DisplayList.h"
#include "tgfx/layers/Layer.h"

namespace pagx {

namespace {

using ResolvedTargets = std::vector<std::pair<Node*, std::vector<Channel*>>>;
using CollectChildCompositionsFunction = void (*)(const PAGLayer*, std::vector<PAGComposition*>&);

struct TimelineReplayAccess {
  std::unique_ptr<RuntimeBinding> PAGComposition::*binding;
  std::vector<std::shared_ptr<PAGTimeline>> PAGComposition::*timelines;
  ResolvedTargets PAGAnimation::*targets;
  CollectChildCompositionsFunction collectChildren;
};

// A document may back many composition slots. Validate each document once per batch before
// syncChildren or an in-place refresh can change any runtime binding.
bool ValidateSceneChannels(const PAGXDocument* root) {
  std::vector<const PAGXDocument*> pending = {root};
  std::unordered_set<const PAGXDocument*> visited;
  while (!pending.empty()) {
    auto* document = pending.back();
    pending.pop_back();
    if (!visited.insert(document).second) {
      continue;
    }
    std::vector<std::string> errors;
    if (!ValidateNodeChannels(*document, &errors, nullptr)) {
      LOGE("PAGScene: %s", errors.empty() ? "conflicting node channels" : errors.front().c_str());
      return false;
    }
    for (const auto& node : document->nodes) {
      if (node->nodeType() == NodeType::Layer) {
        auto* layer = static_cast<const Layer*>(node.get());
        if (layer->externalDoc != nullptr) {
          pending.push_back(layer->externalDoc.get());
        }
      }
    }
  }
  return true;
}

void UnregisterCompositionDocuments(PAGComposition* root, PAGScene* scene,
                                    PAGXDocument* PAGComposition::*documentMember,
                                    CollectChildCompositionsFunction collectChildren,
                                    void (PAGXDocument::*unregisterScene)(PAGScene*)) {
  std::vector<PAGComposition*> pending = {root};
  std::unordered_set<PAGXDocument*> visited = {};
  while (!pending.empty()) {
    auto* comp = pending.back();
    pending.pop_back();
    if (comp == nullptr) {
      continue;
    }
    auto* document = comp->*documentMember;
    if (document != nullptr && visited.insert(document).second) {
      (document->*unregisterScene)(scene);
    }
    collectChildren(comp, pending);
  }
}

void ReapplyCompositionTreeDataBinds(
    PAGComposition* comp, const Node* targetNode, RuntimeBinding* scopeBinding,
    std::unique_ptr<DataBindRuntime> PAGComposition::*runtimeMember,
    CollectChildCompositionsFunction collectChildren) {
  if (comp == nullptr) {
    return;
  }
  auto* runtime = (comp->*runtimeMember).get();
  if (runtime != nullptr && runtime->getBoundBinding() == scopeBinding) {
    runtime->reapplyForTarget(targetNode);
  }
  std::vector<PAGComposition*> childComps = {};
  collectChildren(comp, childComps);
  for (auto* childComp : childComps) {
    ReapplyCompositionTreeDataBinds(childComp, targetNode, scopeBinding, runtimeMember,
                                    collectChildren);
  }
}

bool BindingCoversDirtyNodes(const RuntimeBinding* binding,
                             const std::unordered_set<const Node*>& dirtySet) {
  if (binding == nullptr) {
    return false;
  }
  for (const auto* node : dirtySet) {
    if (node != nullptr && binding->contains(node)) {
      return true;
    }
  }
  return false;
}

bool TimelineCanTargetDirtyNodes(const PAGTimeline* timeline,
                                 ResolvedTargets PAGAnimation::*targetsMember,
                                 const std::unordered_set<const Node*>& dirtySet) {
  if (timeline == nullptr || timeline->type() != TimelineType::Animation) {
    return true;
  }
  const auto& resolved = static_cast<const PAGAnimation*>(timeline)->*targetsMember;
  if (resolved.empty()) {
    return true;
  }
  for (const auto& entry : resolved) {
    auto* target = entry.first;
    if (target == nullptr) {
      continue;
    }
    // Content-node edits are collapsed to their owning Layer. A non-Layer target's channel may
    // therefore have been reset even when the dirty set does not contain the target itself.
    if (target->nodeType() != NodeType::Layer || dirtySet.find(target) != dirtySet.end()) {
      return true;
    }
  }
  return false;
}

void ApplyTimelinesForDirtyNodes(PAGComposition* comp, const TimelineReplayAccess& access,
                                 const std::unordered_set<const Node*>& dirtySet) {
  if (comp == nullptr) {
    return;
  }
  if (BindingCoversDirtyNodes((comp->*access.binding).get(), dirtySet)) {
    for (auto& timeline : comp->*access.timelines) {
      if (timeline != nullptr &&
          TimelineCanTargetDirtyNodes(timeline.get(), access.targets, dirtySet)) {
        timeline->apply();
      }
    }
  }
  std::vector<PAGComposition*> childComps = {};
  access.collectChildren(comp, childComps);
  for (auto* childComp : childComps) {
    ApplyTimelinesForDirtyNodes(childComp, access, dirtySet);
  }
}

}  // namespace

// Decodes an <Image> resource node into a PAGImage using the same precedence as the renderer's
// ImagePattern path: host-injected data first, then an inline data URI, then an external file path.
// Returns nullptr for a null node or one with no usable source.
static std::shared_ptr<PAGImage> DecodeImageNode(const Image* imageNode) {
  if (imageNode == nullptr) {
    return nullptr;
  }
  if (imageNode->data) {
    return PAGImage::MakeFromData(imageNode->data);
  }
  if (IsDataUri(imageNode->filePath)) {
    return PAGImage::MakeFromDataURI(imageNode->filePath);
  }
  if (!imageNode->filePath.empty()) {
    return PAGImage::MakeFromPath(imageNode->filePath);
  }
  return nullptr;
}

PAGScene::PAGScene() = default;

std::shared_ptr<PAGScene> PAGScene::Make(std::shared_ptr<PAGXDocument> document) {
  if (document == nullptr) {
    return nullptr;
  }
  if (DocumentHasConflictingImportSources(document.get())) {
    LOGE("Layer cannot declare both 'composition' and 'import' sources.");
    return nullptr;
  }
  if (!document->isLayoutApplied()) {
    document->applyLayout();
  }
  if (!document->isLayoutApplied() || document->hasUnresolvedImports()) {
    LOGE("PAGScene::Make() aborted: layout failed or an active import remains unresolved.");
    return nullptr;
  }
  if (!ValidateSceneChannels(document.get())) {
    return nullptr;
  }
  // A cyclic external composition reference leaves the document partially laid out: applyLayout()
  // aborts the offending subtree but the rest of the tree looks valid. Building a scene on top of
  // that inconsistent state would render a malformed tree, so refuse construction when a cycle was
  // reported. Other (non-fatal) parse errors such as duplicate ids do not block construction.
  for (const auto& error : document->errors) {
    if (error.rfind("Cyclic external composition reference detected", 0) == 0) {
      LOGE("PAGScene::Make() aborted: %s", error.c_str());
      return nullptr;
    }
  }
  // A document with a broken default target view must not fall back to rendering the whole
  // canvas: the output would silently include ancestor and surrounding content.
  const Layer* outputTarget = nullptr;
  std::string outputViewError;
  auto outputViewStatus = ResolveOutputView(document.get(), &outputTarget, &outputViewError);
  if (outputViewStatus == OutputViewStatus::Invalid) {
    LOGE("PAGScene::Make() aborted: %s", outputViewError.c_str());
    return nullptr;
  }
  auto scene = std::shared_ptr<PAGScene>(new PAGScene());
  scene->document = document;
  // The runtime tree build captures the validation snapshot from these fields instead of resolving
  // the same declaration a second time.
  scene->outputViewStatus = outputViewStatus;
  scene->outputTargetNode = outputTarget;
  scene->outputViewError = std::move(outputViewError);
  scene->displayList = std::make_unique<tgfx::DisplayList>();
  scene->displayOptions = std::unique_ptr<PAGDisplayOptions>(new PAGDisplayOptions(scene.get()));
  scene->buildRuntimeTree(true, false);
  return scene;
}

void PAGScene::buildRuntimeTree(bool preResolvedOutputView, bool validateChannels) {
  // A rebuild destroys the runtime tree the wrapper was inserted into. Restore the original tree
  // and drop the prepared state before removing the old root or replacing the binding.
  outputTargetState.reset();
  if (!document->isLayoutApplied()) {
    // A detach must rebuild before releasing its old domain, without mounting that import again.
    std::unordered_set<const PAGXDocument*> visited = {};
    document->applyLayout(nullptr, visited, nullptr, false);
  }
  if (!document->isLayoutApplied()) {
    LOGE("PAGScene runtime rebuild aborted: document layout failed.");
    return;
  }
  if (validateChannels && !ValidateSceneChannels(document.get())) {
    return;
  }
  auto buildResult = LayerBuilder::BuildForRuntime(document.get(), false);
  if (buildResult.root == nullptr) {
    return;
  }
  UnregisterCompositionDocuments(_rootComposition.get(), this, &PAGComposition::document,
                                 &PAGComposition::CollectChildCompositions,
                                 &PAGXDocument::unregisterLiveScene);
  // Detach any previously built tree (a rebuild after an external-document edit) so the display list
  // and timeline cache do not retain stale runtime layers.
  if (_rootComposition != nullptr && _rootComposition->runtimeLayer != nullptr) {
    _rootComposition->runtimeLayer->removeFromParent();
  }
  // A rebuild destroys the previous runtime tree and recreates all view models, so any pending
  // notifications held as raw PAGViewModelValue* would dangle. We therefore intentionally drop the
  // pending list and force-exit any active SuppressDelegation scope here. This means that if a
  // rebuild happens inside an active SuppressDelegation guard, its deferred observer notifications
  // are silently discarded (the guard's destructor later finds an empty list): the values they
  // referenced are being destroyed, so re-dispatching them is unsafe. Callers must not rely on
  // deferred notifications surviving a runtime-tree rebuild.
  pendingNotifications.clear();
  suppressNotify = false;
  instantiatedTimelines.clear();
  auto rootComp = std::shared_ptr<PAGComposition>(
      new PAGComposition(nullptr, std::move(buildResult.root), shared_from_this()));
  *rootComp->binding = std::move(buildResult.binding);
  rootComp->document = document.get();
  _rootComposition = rootComp;
  std::unordered_set<const Composition*> visited = {};
  _rootComposition->buildChildren(document->layers, visited);
  displayList->root()->addChild(rootComp->runtimeLayer);
  // Eagerly create top-level PAGStateMachine instances so DataBindRuntime can resolve
  // DataBind targets that reference state machines during buildViewModels().
  for (auto* node : document->animations) {
    if (node != nullptr && node->nodeType() == NodeType::StateMachine) {
      auto* smNode = static_cast<StateMachine*>(node);
      if (instantiatedTimelines.find(smNode) == instantiatedTimelines.end()) {
        // Construct with a null binding so the state machine's inner PAGAnimation instances resolve
        // the scene's current root binding lazily at apply time. A user-cached handle then survives
        // a runtime-tree rebuild (foreign external-doc edit) that replaces _rootComposition and
        // frees the old binding, instead of dereferencing a dangling binding.
        auto instance = std::shared_ptr<PAGStateMachine>(
            new PAGStateMachine(smNode, nullptr, document.get(), shared_from_this()));
        instantiatedTimelines.emplace(smNode, instance);
        _rootComposition->binding->setTarget(
            smNode, std::make_unique<StateMachineInputTarget>(instance, smNode));
      }
    }
  }
  buildViewModels();
  // Cache the flat TextHolder list so flushTextHolders / hasContentChanged iterate it directly
  // instead of walking the composition tree every frame.
  collectTextHolders();
  outputViewDirty = true;
  if (preResolvedOutputView) {
    captureOutputViewValidation();
  } else {
    resolveOutputTarget();
  }
  document->registerLiveScene(shared_from_this());
}

void PAGScene::resolveOutputTarget() {
  const auto previousStatus = outputViewStatus;
  outputTargetNode = nullptr;
  outputViewError.clear();
  outputViewStatus = ResolveOutputView(document.get(), &outputTargetNode, &outputViewError);
  if (previousStatus != OutputViewStatus::None && outputViewStatus == OutputViewStatus::None) {
    wholeCanvasRedrawPending = true;
  }
  captureOutputViewValidation();
}

void PAGScene::captureOutputViewValidation() {
  ++outputViewValidationRuns;
  if (outputViewStatus != OutputViewStatus::Valid || document == nullptr ||
      outputTargetNode == nullptr) {
    outputViewValidation.reset();
    return;
  }
  if (outputViewValidation == nullptr) {
    outputViewValidation = std::make_unique<OutputViewValidationSnapshot>();
  }
  if (!CaptureOutputViewValidation(*document, outputTargetNode, outputViewValidation.get())) {
    outputViewValidation.reset();
  }
}

bool PAGScene::canReuseOutputViewValidation(const std::vector<Node*>& reportedDirty,
                                            bool layoutChanged) const {
  if (outputViewStatus != OutputViewStatus::Valid || outputViewValidation == nullptr ||
      document == nullptr) {
    return false;
  }
  return CanReuseOutputViewValidation(*document, reportedDirty, layoutChanged,
                                      *outputViewValidation);
}

bool PAGScene::ensureOutputTargetState() {
  auto root = _rootComposition != nullptr ? _rootComposition->runtimeLayer : nullptr;
  auto target = _rootComposition != nullptr && _rootComposition->binding != nullptr
                    ? _rootComposition->binding->get<tgfx::Layer>(outputTargetNode)
                    : nullptr;
  if (root == nullptr || target == nullptr) {
    outputTargetState.reset();
    return false;
  }
  if (outputTargetState != nullptr) {
    // A state that was already created may only be reused. A different binding or a disturbed
    // hookup means the tree changed without an invalidation path: fail rather than silently
    // re-hooking and reporting the frame as drawn. Only explicit invalidation resets the state.
    if (!outputTargetState->binds(root, target)) {
      return false;
    }
    return outputTargetState->isPrepared();
  }
  // No state yet: this is either the first draw or a draw after an explicit invalidation.
  outputTargetState = std::make_unique<OutputTargetState>();
  if (!outputTargetState->prepare(root, target)) {
    outputTargetState.reset();
    return false;
  }
  return true;
}

std::shared_ptr<PAGViewModel> PAGScene::CreateViewModelFromSchema(
    ViewModel* schema, const std::shared_ptr<PAGScene>& scene,
    std::unordered_set<const ViewModel*>& visited) {
  if (schema == nullptr) return nullptr;
  // Guard against cyclic viewModelRef chains (A -> B -> A) which would recurse forever; the
  // importer does not reject such cycles, so stop at a schema already on the current path. The
  // schema is erased on return so two sibling properties referencing the same schema each get
  // their own instance rather than being mistaken for a cycle.
  if (!visited.insert(schema).second) return nullptr;
  auto vm = std::shared_ptr<PAGViewModel>(new PAGViewModel());
  vm->_id = schema->id;
  for (auto* prop : schema->properties) {
    if (prop == nullptr) continue;
    std::shared_ptr<PAGViewModelValue> value = nullptr;
    switch (prop->propertyType) {
      case ViewModelPropertyType::Number: {
        auto v = std::make_shared<PAGViewModelValueNumber>();
        v->propertyValue = prop->defaultNumber;
        v->type = ViewModelPropertyType::Number;
        value = std::move(v);
        break;
      }
      case ViewModelPropertyType::String: {
        auto v = std::make_shared<PAGViewModelValueString>();
        v->propertyValue = prop->defaultString;
        v->type = ViewModelPropertyType::String;
        value = std::move(v);
        break;
      }
      case ViewModelPropertyType::Boolean: {
        auto v = std::make_shared<PAGViewModelValueBoolean>();
        v->propertyValue = prop->defaultBoolean;
        v->type = ViewModelPropertyType::Boolean;
        value = std::move(v);
        break;
      }
      case ViewModelPropertyType::Color: {
        auto v = std::make_shared<PAGViewModelValueColor>();
        v->propertyValue = prop->defaultColor;
        v->type = ViewModelPropertyType::Color;
        value = std::move(v);
        break;
      }
      case ViewModelPropertyType::Image: {
        auto v = std::make_shared<PAGViewModelValueImage>();
        // Decode from the referenced <Image> resource. Remember the source node so a later resource
        // change (host loadFileData) can re-decode this value, unless the business side has assigned
        // its own value in the meantime (tracked by userAssigned).
        v->sourceImage = prop->defaultImage;
        v->propertyValue = DecodeImageNode(prop->defaultImage);
        v->type = ViewModelPropertyType::Image;
        value = std::move(v);
        break;
      }
      case ViewModelPropertyType::ViewModel: {
        auto v = std::make_shared<PAGViewModelValueViewModel>();
        v->type = ViewModelPropertyType::ViewModel;
        // Instantiate the nested VM from the referenced schema now, so a property declared as
        // ViewModel carries its child instance regardless of whether a Composition later binds
        // it. DataBind source paths ($vm.child.leaf) and referenceViewModel() both rely on this
        // link being present; without it, a pure data-nesting declaration (no Composition) could
        // neither be read through the VM API nor resolved by DataContext.
        if (prop->viewModelRef != nullptr) {
          v->referenceInstance = CreateViewModelFromSchema(prop->viewModelRef, scene, visited);
        }
        value = std::move(v);
        break;
      }
      case ViewModelPropertyType::Enum: {
        auto v = std::make_shared<PAGViewModelValueEnum>();
        v->propertyValue = prop->defaultEnum;
        v->type = ViewModelPropertyType::Enum;
        value = std::move(v);
        break;
      }
      case ViewModelPropertyType::Trigger: {
        auto v = std::make_shared<PAGViewModelValueTrigger>();
        v->type = ViewModelPropertyType::Trigger;
        value = std::move(v);
        break;
      }
    }
    if (value) {
      value->propertyName = prop->name;
      value->setScene(scene);
      value->converter = prop->dataConverter;
      std::shared_ptr<PropertyData> pd;
      switch (prop->propertyType) {
        case ViewModelPropertyType::Number: {
          auto d = std::make_shared<NumberPropertyData>();
          d->defaultValue = prop->defaultNumber;
          if (prop->minValue.has_value()) d->minValue = prop->minValue;
          if (prop->maxValue.has_value()) d->maxValue = prop->maxValue;
          pd = d;
          break;
        }
        case ViewModelPropertyType::String: {
          auto d = std::make_shared<StringPropertyData>();
          d->defaultValue = prop->defaultString;
          pd = d;
          break;
        }
        case ViewModelPropertyType::Boolean: {
          auto d = std::make_shared<BooleanPropertyData>();
          d->defaultValue = prop->defaultBoolean;
          pd = d;
          break;
        }
        case ViewModelPropertyType::Color: {
          auto d = std::make_shared<ColorPropertyData>();
          d->defaultValue = prop->defaultColor;
          pd = d;
          break;
        }
        case ViewModelPropertyType::Image: {
          auto d = std::make_shared<ImagePropertyData>();
          pd = d;
          break;
        }
        case ViewModelPropertyType::ViewModel: {
          auto d = std::make_shared<ViewModelPropertyData>();
          if (prop->viewModelRef != nullptr) d->viewModelId = prop->viewModelRef->id;
          pd = d;
          break;
        }
        case ViewModelPropertyType::Enum: {
          auto d = std::make_shared<EnumPropertyData>();
          d->options = prop->enumOptions;
          d->defaultValue = prop->defaultEnum;
          pd = d;
          break;
        }
        case ViewModelPropertyType::Trigger: {
          auto d = std::make_shared<TriggerPropertyData>();
          pd = d;
          break;
        }
      }
      pd->propertyName = prop->name;
      pd->customDataMap = prop->customData;
      value->pd = std::move(pd);
      // The importer rejects empty and duplicate property names, so a schema reaching this point is
      // expected to have unique non-empty names; keeping propertyMap and propertyList consistent
      // relies on that invariant.
      DEBUG_ASSERT(!prop->name.empty() &&
                   vm->propertyMap.find(prop->name) == vm->propertyMap.end());
      vm->propertyMap[prop->name] = value;
      vm->propertyList.push_back(value);
    }
  }
  visited.erase(schema);
  return vm;
}

void PAGScene::buildNestedViewModels(PAGComposition* parentComp) {
  if (parentComp == nullptr) return;
  std::vector<PAGComposition*> childComps = {};
  PAGComposition::CollectChildCompositions(parentComp, childComps);
  for (auto* childComp : childComps) {
    const auto* sourceLayer = childComp->node;
    if (sourceLayer == nullptr || sourceLayer->composition == nullptr) continue;
    const auto* compSchema = sourceLayer->composition;
    std::shared_ptr<PAGViewModel> childVM = nullptr;
    if (compSchema->viewModel != nullptr) {
      // Reuse the nested VM the parent already declared for this slot (instantiated from the
      // property's viewModelRef during the parent VM creation) when present, so the Composition
      // shares the parent's instance rather than building a divergent one. An open slot (property
      // declared without viewModelRef) is back-filled here from the Composition's own schema.
      std::shared_ptr<PAGViewModelValueViewModel> parentSlot;
      if (parentComp->compositionViewModel != nullptr && !sourceLayer->vmContext.empty()) {
        auto propName = sourceLayer->vmContext;
        if (propName.find("$vm.") == 0) propName = propName.substr(4);
        parentSlot = parentComp->compositionViewModel->propertyViewModel(propName);
        if (parentSlot != nullptr) {
          childVM = parentSlot->referenceInstance;
        }
      }
      if (childVM == nullptr) {
        std::unordered_set<const ViewModel*> nestedVisited = {};
        childVM = PAGScene::CreateViewModelFromSchema(compSchema->viewModel, shared_from_this(),
                                                      nestedVisited);
        if (parentSlot != nullptr) {
          parentSlot->referenceInstance = childVM;
        }
      }
      childComp->compositionViewModel = childVM;
    }
    // A nested Composition may carry DataBinds that reference a parent ViewModel property even when
    // it has no ViewModel of its own. Build a DataContext (with null VM when absent) chained to the
    // parent so resolve() can walk up to the parent VM. Binding is deferred to buildViewModels'
    // final pass: a parent dataBind may descend through a ViewModel reference into a nested
    // instance, and DataBindRuntime::bind() resolves (and caches) source paths once, so every
    // referenceInstance must be linked before any bind() runs.
    if (compSchema->viewModel != nullptr || !compSchema->dataBinds.empty()) {
      childComp->dataBindRuntime = std::make_unique<DataBindRuntime>();
      auto dataCtx = std::make_shared<DataContext>(childVM);
      if (parentComp->dataContext != nullptr) dataCtx->parent(parentComp->dataContext);
      childComp->dataContext = dataCtx;
    }
    buildNestedViewModels(childComp);
  }
}

void PAGScene::buildViewModels() {
  auto self = shared_from_this();
  std::unordered_set<const ViewModel*> visited = {};
  rootViewModel = PAGScene::CreateViewModelFromSchema(document->viewModel, self, visited);
  if (rootViewModel != nullptr && _rootComposition != nullptr) {
    _rootComposition->compositionViewModel = rootViewModel;
    _rootComposition->dataBindRuntime = std::make_unique<DataBindRuntime>();
    _rootComposition->dataContext = std::make_shared<DataContext>(rootViewModel);
  }
  if (_rootComposition == nullptr) {
    return;
  }
  // Build the entire nested ViewModel tree (VMs, contexts, referenceInstance links) before binding
  // any dataBinds. DataBindRuntime::bind() resolves each source path once and caches the result, so
  // a cross-level source such as "$vm.nestedRef.childProp" only resolves correctly after every
  // nested referenceInstance is linked. Binding eagerly during tree construction would resolve such
  // a path to null and permanently drop the bind.
  buildNestedViewModels(_rootComposition.get());
  // Deferred binding pass over the whole composition tree. Root binds document->dataBinds against
  // the document; each nested composition binds its own schema's dataBinds against its document.
  std::vector<PAGComposition*> pending = {_rootComposition.get()};
  while (!pending.empty()) {
    auto* comp = pending.back();
    pending.pop_back();
    if (comp->dataBindRuntime != nullptr) {
      const std::vector<DataBind*>* binds = nullptr;
      PAGXDocument* bindDoc = nullptr;
      if (comp == _rootComposition.get()) {
        binds = &document->dataBinds;
        bindDoc = document.get();
      } else if (comp->node != nullptr && comp->node->composition != nullptr) {
        binds = &comp->node->composition->dataBinds;
        bindDoc = comp->document;
      }
      if (binds != nullptr && !binds->empty()) {
        comp->dataBindRuntime->bind(*binds, comp->dataContext.get(), bindDoc, comp->binding.get());
      }
    }
    std::vector<PAGComposition*> childComps = {};
    PAGComposition::CollectChildCompositions(comp, childComps);
    for (auto* childComp : childComps) {
      pending.push_back(childComp);
    }
  }
}

PAGScene::~PAGScene() {
  // Release the wrapper while the runtime tree is still alive so it can restore the original
  // parent, child order and mask ownership.
  outputTargetState.reset();
  UnregisterCompositionDocuments(_rootComposition.get(), this, &PAGComposition::document,
                                 &PAGComposition::CollectChildCompositions,
                                 &PAGXDocument::unregisterLiveScene);
  if (document != nullptr) {
    document->unregisterLiveScene(this);
  }
}

std::vector<std::string> PAGScene::getAnimationIds() const {
  std::vector<std::string> ids = {};
  if (document == nullptr) {
    return ids;
  }
  for (auto* node : document->animations) {
    if (node != nullptr && node->nodeType() == NodeType::Animation) {
      ids.push_back(static_cast<Animation*>(node)->id);
    }
  }
  return ids;
}

std::shared_ptr<PAGAnimation> PAGScene::getAnimation(const std::string& id) {
  if (document == nullptr) {
    return nullptr;
  }
  Animation* matched = nullptr;
  for (auto* node : document->animations) {
    if (node != nullptr && node->nodeType() == NodeType::Animation) {
      auto* animation = static_cast<Animation*>(node);
      if (animation->id == id) {
        matched = animation;
        break;
      }
    }
  }
  if (matched == nullptr) {
    return nullptr;
  }
  auto it = instantiatedTimelines.find(matched);
  if (it != instantiatedTimelines.end()) {
    return std::static_pointer_cast<PAGAnimation>(it->second);
  }
  // Construct with a null binding so the timeline resolves the scene's current root binding lazily
  // at apply time. A user-cached handle then survives a runtime-tree rebuild (foreign external-doc
  // edit) that replaces _rootComposition and frees the old binding, instead of dangling.
  auto timeline = std::shared_ptr<PAGAnimation>(
      new PAGAnimation(matched, nullptr, document.get(), weak_from_this()));
  instantiatedTimelines.emplace(matched, timeline);
  return timeline;
}

std::shared_ptr<PAGTimeline> PAGScene::getDefaultTimeline() {
  if (document == nullptr || document->animations.empty()) {
    return nullptr;
  }
  for (auto* node : document->animations) {
    if (node == nullptr) {
      continue;
    }
    if (node->nodeType() == NodeType::Animation) {
      return getAnimation(static_cast<Animation*>(node)->id);
    }
    if (node->nodeType() == NodeType::StateMachine) {
      return getStateMachineTimeline(static_cast<StateMachine*>(node)->id);
    }
  }
  return nullptr;
}

std::vector<std::string> PAGScene::getStateMachineIds() const {
  std::vector<std::string> ids = {};
  if (document == nullptr) {
    return ids;
  }
  for (auto* node : document->animations) {
    if (node != nullptr && node->nodeType() == NodeType::StateMachine) {
      ids.push_back(static_cast<StateMachine*>(node)->id);
    }
  }
  return ids;
}

std::shared_ptr<PAGStateMachine> PAGScene::getStateMachineTimeline(const std::string& id) {
  if (document == nullptr) {
    return nullptr;
  }
  StateMachine* matched = nullptr;
  for (auto* node : document->animations) {
    if (node != nullptr && node->nodeType() == NodeType::StateMachine) {
      auto* stateMachine = static_cast<StateMachine*>(node);
      if (stateMachine->id == id) {
        matched = stateMachine;
        break;
      }
    }
  }
  if (matched == nullptr) {
    return nullptr;
  }
  auto it = instantiatedTimelines.find(matched);
  if (it != instantiatedTimelines.end()) {
    return std::static_pointer_cast<PAGStateMachine>(it->second);
  }
  if (_rootComposition == nullptr) {
    return nullptr;
  }
  // Construct with a null binding so the state machine's inner PAGAnimation instances resolve the
  // scene's current root binding lazily at apply time, keeping a user-cached handle valid across a
  // runtime-tree rebuild that frees the old binding (mirrors getAnimation).
  auto timeline = std::shared_ptr<PAGStateMachine>(
      new PAGStateMachine(matched, nullptr, document.get(), weak_from_this()));
  instantiatedTimelines.emplace(matched, timeline);
  _rootComposition->binding->setTarget(
      matched, std::make_unique<StateMachineInputTarget>(timeline, matched));
  // The fresh instance starts with inputs at their declared defaults, and the data-bind pass ran
  // when the scene was built, so no dirty entry will re-push the bound ones. Re-apply the
  // ViewModel's current values now; without this the state machine would evaluate conditions
  // against the declared defaults until the next ViewModel change. A lazily created top-level
  // instance has a null binding resolved to the root binding here, so the re-apply only touches
  // the root runtime's entries.
  reapplyDataBindsForTarget(matched, timeline->effectiveBinding());
  return timeline;
}

std::shared_ptr<PAGComposition> PAGScene::rootComposition() const {
  return _rootComposition;
}

bool PAGScene::draw(const std::shared_ptr<PAGSurface>& surface, bool autoClear) {
  if (surface == nullptr || surface->drawable == nullptr) {
    return false;
  }
  if (_rootComposition == nullptr || _rootComposition->runtimeLayer == nullptr) {
    return false;
  }
  flushDataBinds();
  flushTextHolders();
  auto& drawable = surface->drawable;
  auto device = drawable->getDevice();
  if (device == nullptr) {
    return false;
  }
  auto* context = pag::Devices::LockContext(device);
  if (context == nullptr) {
    return false;
  }
  if (!renderTo(surface, context, autoClear)) {
    device->unlock();
    return false;
  }
  drawable->present(context);
  device->unlock();
  return true;
}

bool PAGScene::renderTo(const std::shared_ptr<PAGSurface>& surface, tgfx::Context* context,
                        bool autoClear) {
  auto outputBounds = getOutputBounds();
  if (outputViewStatus != OutputViewStatus::None && !outputBounds.has_value()) {
    // The declaration cannot be rendered, so there is nothing left to redraw. Release any prepared
    // wrapper and consume the flag to keep hosts from retrying the same failed draw forever.
    outputTargetState.reset();
    outputViewDirty = false;
    return false;
  }
  auto zoomScale = outputBounds.has_value() ? displayList->zoomScale() : 1.0f;
  if (!(zoomScale > 0.0f)) {
    outputViewDirty = false;
    return false;
  }
  auto tgfxSurface = surface->drawable->getSurface(context);
  if (tgfxSurface == nullptr) {
    return false;
  }
  if (outputBounds.has_value()) {
    auto canvas = tgfxSurface->getCanvas();
    // The surface keeps one Canvas across frames, so the view transform must be scoped to this
    // draw. Otherwise every frame accumulates the translate/scale and the content drifts out of
    // the output window.
    tgfx::AutoCanvasRestore canvasRestore(canvas);
    const auto& background = displayList->backgroundColor();
    if (autoClear) {
      canvas->clear(background);
    } else if (background.alpha > 0.0f) {
      canvas->drawColor(background);
    }
    const auto& contentOffset = displayList->contentOffset();
    const auto& bounds = *outputBounds;
    ApplyOutputViewTransform(canvas, bounds, zoomScale, contentOffset);
    // Clip target content in root coordinates. Pixels outside the output window retain the
    // background if the surface was cleared.
    canvas->clipRect(tgfx::Rect::MakeXYWH(bounds.x, bounds.y, bounds.width, bounds.height));
    // Prepare the reusable wrapper just before drawing. A failure here or in draw() must not
    // consume the pending redraw: the host has to retry once the tree is repaired.
    if (!ensureOutputTargetState() || !outputTargetState->draw(canvas)) {
      return false;
    }
    clearAllViewModelsDirty();
    outputViewDirty = false;
    return true;
  }
  outputTargetState.reset();
  displayList->render(tgfxSurface.get(), autoClear);
  clearAllViewModelsDirty();
  wholeCanvasRedrawPending = false;
  return true;
}

std::optional<Rect> PAGScene::getOutputBounds() const {
  if (outputViewStatus != OutputViewStatus::Valid || document == nullptr) {
    return std::nullopt;
  }
  // A valid declaration always carries bounds. A host that cleared the field directly gets no
  // bounds here, so draw() fails safely instead of rendering outside the declared window.
  return document->outputBounds;
}

OutputViewInfo PAGScene::getOutputViewInfo() const {
  return currentOutputViewInfo();
}

OutputViewInfo PAGScene::currentOutputViewInfo() const {
  OutputViewInfo info = {};
  info.status = outputViewStatus;
  if (outputViewStatus == OutputViewStatus::Valid) {
    if (document == nullptr || !document->outputBounds.has_value()) {
      info.status = OutputViewStatus::Invalid;
      info.error = "The 'outputBounds' attribute was cleared without notifying the scene.";
    } else {
      info.bounds = document->outputBounds;
    }
  } else if (outputViewStatus == OutputViewStatus::Invalid) {
    info.error = outputViewError;
  }
  return info;
}

float PAGScene::width() const {
  return document != nullptr ? document->width : 0.0f;
}

float PAGScene::height() const {
  return document != nullptr ? document->height : 0.0f;
}

PAGDisplayOptions* PAGScene::getDisplayOptions() const {
  return displayOptions.get();
}

void PAGScene::advanceAndApply(int64_t deltaMicroseconds) {
  if (_rootComposition != nullptr) {
    _rootComposition->advance(deltaMicroseconds);
    _rootComposition->apply();
  }
}

std::shared_ptr<PAGViewModel> PAGScene::viewModel() const {
  return rootViewModel;
}

void PAGScene::flushDataBinds() {
  if (_rootComposition != nullptr) _rootComposition->updateDataBinds();
}

void PAGScene::flushTextHolders() {
  if (document == nullptr) {
    return;
  }
  auto* fontConfig = &document->_fontConfig;
  for (auto& holder : textHolders) {
    if (holder != nullptr) {
      holder->flush(fontConfig);
    }
  }
}

void PAGScene::collectTextHolders() {
  textHolders.clear();
  if (_rootComposition != nullptr) {
    _rootComposition->collectTextHolders(textHolders);
  }
}

void PAGScene::clearAllViewModelsDirty() {
  if (_rootComposition != nullptr) {
    ClearCompositionTreeDirty(_rootComposition.get());
  }
}

void PAGScene::ClearCompositionTreeDirty(PAGComposition* comp) {
  if (comp == nullptr) {
    return;
  }
  if (comp->compositionViewModel != nullptr) {
    comp->compositionViewModel->clearDirty();
  }
  std::vector<PAGComposition*> childComps = {};
  PAGComposition::CollectChildCompositions(comp, childComps);
  for (auto* childComp : childComps) {
    ClearCompositionTreeDirty(childComp);
  }
}

void PAGScene::reapplyDataBindsForTarget(const Node* targetNode, RuntimeBinding* scopeBinding) {
  if (targetNode == nullptr || scopeBinding == nullptr) {
    return;
  }
  if (_rootComposition != nullptr) {
    ReapplyCompositionTreeDataBinds(_rootComposition.get(), targetNode, scopeBinding,
                                    &PAGComposition::dataBindRuntime,
                                    &PAGComposition::CollectChildCompositions);
  }
}

void PAGScene::RefreshViewModelImages(PAGComposition* comp,
                                      const std::unordered_set<const Image*>& changed) {
  if (comp == nullptr) {
    return;
  }
  if (comp->compositionViewModel != nullptr) {
    for (const auto& value : comp->compositionViewModel->properties()) {
      if (value == nullptr || value->valueType() != ViewModelPropertyType::Image) {
        continue;
      }
      auto* imageValue = static_cast<PAGViewModelValueImage*>(value.get());
      if (imageValue->sourceImage == nullptr ||
          changed.find(imageValue->sourceImage) == changed.end()) {
        continue;
      }
      // Preserve a business-side assignment: only re-decode the schema default while the value has
      // not been explicitly assigned through the public setter. Route through
      // setValueInternal(fromVM=true) so observers fire and dependent DataBinds are marked dirty
      // (the new image reaches bound targets on the next draw).
      if (imageValue->userAssigned) {
        continue;
      }
      imageValue->setValueInternal(DecodeImageNode(imageValue->sourceImage), true);
    }
  }
  std::vector<PAGComposition*> childComps = {};
  PAGComposition::CollectChildCompositions(comp, childComps);
  for (auto* childComp : childComps) {
    RefreshViewModelImages(childComp, changed);
  }
}

void PAGScene::onImageResourcesChanged(const std::vector<Image*>& changedImages) {
  if (changedImages.empty() || _rootComposition == nullptr) {
    return;
  }
  outputViewDirty = true;
  // Image replacement can rebuild layer content; conservatively drop the prepared wrapper so the
  // next draw hooks into the current tree while keeping the existing refresh and dirty behavior.
  outputTargetState.reset();
  std::unordered_set<const Image*> changed(changedImages.begin(), changedImages.end());
  RefreshViewModelImages(_rootComposition.get(), changed);
}

// Walks the runtime path from layer up to hitRoot and applies the per-layer hit constraints TGFX
// would apply while traversing the whole tree: hidden layers, scroll rects and masks. hitRoot
// itself is checked and then stops the walk, so ancestors above the query root still contribute
// coordinates but never reject a hit the rendered subtree would accept.
static bool CanHitLayerPath(tgfx::Layer* layer, const tgfx::Layer* hitRoot, const Point& rootPoint,
                            bool pixelHitTest) {
  auto globalPoint = tgfx::Point::Make(rootPoint.x, rootPoint.y);
  for (auto* current = layer; current != nullptr; current = current->parent()) {
    if (!current->visible()) {
      return false;
    }
    auto scrollRect = current->scrollRect();
    if (!scrollRect.isEmpty()) {
      auto localPoint = current->globalToLocal(globalPoint);
      if (!scrollRect.contains(localPoint.x, localPoint.y)) {
        return false;
      }
    }
    auto mask = current->mask();
    if (mask != nullptr && !mask->hitTestPoint(globalPoint.x, globalPoint.y, pixelHitTest)) {
      return false;
    }
    if (current == hitRoot) {
      return true;
    }
  }
  return false;
}

bool PAGScene::prepareHitTest(float surfaceX, float surfaceY, Point* rootPoint,
                              std::shared_ptr<tgfx::Layer>* hitRoot) const {
  if (rootPoint == nullptr || hitRoot == nullptr || displayList == nullptr ||
      _rootComposition == nullptr || _rootComposition->runtimeLayer == nullptr ||
      outputViewStatus == OutputViewStatus::Invalid) {
    return false;
  }
  std::optional<Rect> bounds = std::nullopt;
  if (outputViewStatus == OutputViewStatus::Valid) {
    bounds = getOutputBounds();
    if (!bounds.has_value() || displayList->zoomScale() <= 0.0f) {
      return false;
    }
  }
  float rootX = 0;
  float rootY = 0;
  if (!surfaceToRoot(surfaceX, surfaceY, &rootX, &rootY)) {
    return false;
  }
  *rootPoint = {rootX, rootY};
  if (outputViewStatus == OutputViewStatus::None) {
    *hitRoot = _rootComposition->runtimeLayer;
    return true;
  }
  if (!ToTGFX(*bounds).contains(rootX, rootY)) {
    return false;
  }
  // Always resolve the target from the live binding: a cached runtime pointer would go stale when
  // an edit rebuilds the tree.
  *hitRoot = _rootComposition->binding != nullptr
                 ? _rootComposition->binding->get<tgfx::Layer>(outputTargetNode)
                 : nullptr;
  return *hitRoot != nullptr;
}

bool PAGScene::hitTestLayer(const PAGLayer* layer, float surfaceX, float surfaceY,
                            bool pixelHitTest) const {
  if (layer == nullptr || layer->runtimeLayer == nullptr || layer->rootScene.lock().get() != this) {
    return false;
  }
  Point rootPoint = {};
  std::shared_ptr<tgfx::Layer> hitRoot = nullptr;
  if (!prepareHitTest(surfaceX, surfaceY, &rootPoint, &hitRoot)) {
    return false;
  }
  if (outputViewStatus == OutputViewStatus::Valid) {
    if (!hitRoot->contains(layer->runtimeLayer)) {
      return false;
    }
    if (!CanHitLayerPath(layer->runtimeLayer.get(), hitRoot.get(), rootPoint, pixelHitTest)) {
      return false;
    }
  }
  return layer->runtimeLayer->hitTestPoint(rootPoint.x, rootPoint.y, pixelHitTest);
}

// Maps the tgfx probe results back to PAGLayer handles without a persistent registry. The runtime
// tree can contain helper layers (mask owners, composition slots) that have no PAGLayer, so only
// hits present in the order map are kept. A single walk keeps the mapping in sync with the current
// tree without register/unregister bookkeeping.
std::vector<std::shared_ptr<PAGLayer>> PAGScene::getLayersUnderPoint(float surfaceX,
                                                                     float surfaceY) {
  Point rootPoint = {};
  std::shared_ptr<tgfx::Layer> hitRoot = nullptr;
  if (!prepareHitTest(surfaceX, surfaceY, &rootPoint, &hitRoot)) {
    return {};
  }
  // TGFX skips visibility, scroll rect and mask checks for the layer the query starts from, so the
  // target itself needs the same constraints applied before its subtree is searched.
  if (outputViewStatus == OutputViewStatus::Valid &&
      !CanHitLayerPath(hitRoot.get(), hitRoot.get(), rootPoint, false)) {
    return {};
  }
  auto runtimeHits = hitRoot->getLayersUnderPoint(rootPoint.x, rootPoint.y);
  std::unordered_map<const tgfx::Layer*, size_t> hitOrder = {};
  for (size_t i = 0; i < runtimeHits.size(); ++i) {
    hitOrder.emplace(runtimeHits[i].get(), i);
  }
  std::vector<std::shared_ptr<PAGLayer>> mapped = {};
  mapped.resize(runtimeHits.size());
  std::vector<std::shared_ptr<PAGLayer>> pending = {};
  pending.push_back(_rootComposition);
  while (!pending.empty()) {
    auto layer = pending.back();
    pending.pop_back();
    if (layer == nullptr) {
      continue;
    }
    if (layer->runtimeLayer != nullptr) {
      auto it = hitOrder.find(layer->runtimeLayer.get());
      if (it != hitOrder.end()) {
        mapped[it->second] = layer;
      }
    }
    const auto& children = layer->getChildren();
    pending.insert(pending.end(), children.rbegin(), children.rend());
  }
  std::vector<std::shared_ptr<PAGLayer>> result = {};
  result.reserve(runtimeHits.size());
  for (auto& layer : mapped) {
    if (layer != nullptr) {
      result.push_back(std::move(layer));
    }
  }
  return result;
}

Rect PAGScene::getGlobalBounds(const std::shared_ptr<PAGLayer>& pagLayer) const {
  return boundsInSurface(pagLayer, false);
}

Point PAGScene::outputViewOrigin() const {
  if (outputViewStatus != OutputViewStatus::Valid || document == nullptr ||
      !document->outputBounds.has_value()) {
    return {};
  }
  return {document->outputBounds->x, document->outputBounds->y};
}

bool PAGScene::surfaceToRoot(float surfaceX, float surfaceY, float* rootX, float* rootY) const {
  if (rootX == nullptr || rootY == nullptr) {
    return false;
  }
  float zoomScale = displayList->zoomScale();
  if (zoomScale == 0.0f) {
    return false;
  }
  const auto& contentOffset = displayList->contentOffset();
  const auto origin = outputViewOrigin();
  *rootX = (surfaceX - contentOffset.x) / zoomScale + origin.x;
  *rootY = (surfaceY - contentOffset.y) / zoomScale + origin.y;
  return true;
}

bool PAGScene::rootToSurfaceMatrix(Matrix* out) const {
  if (out == nullptr) {
    return false;
  }
  float zoomScale = displayList->zoomScale();
  const auto& contentOffset = displayList->contentOffset();
  const auto origin = outputViewOrigin();
  *out = {zoomScale,
          0,
          0,
          zoomScale,
          contentOffset.x - origin.x * zoomScale,
          contentOffset.y - origin.y * zoomScale};
  return true;
}

void PAGScene::onOutputViewChanged() {
  outputTargetState.reset();
  outputViewDirty = true;
  resolveOutputTarget();
}

void PAGScene::onNodesChanged(const std::vector<Node*>& dirtyNodes,
                              const std::vector<Node*>& reportedDirty, bool layoutChanged) {
  // Restore and drop the wrapper before any tree edit. refreshNodes() and buildRuntimeTree() can
  // reorder or replace layers, so the prepared hookup cannot survive this entry point. The next
  // valid draw lazily prepares against the refreshed tree.
  outputTargetState.reset();
  // Every content, layout or resource notification invalidates the rendered frame, including the
  // render-only edits that skip declaration validation below.
  outputViewDirty = true;
  // The dirty nodes belong either to this scene's own document or to an external (child) document
  // this scene embeds. A child document dispatches to this scene through its own notifyChange; in
  // that case the nodes are not owned here, and an external composition is built into the runtime
  // tree once, so it cannot be patched in place — rebuild the whole runtime tree from the document.
  bool foreign = false;
  for (auto* node : dirtyNodes) {
    if (node != nullptr && (document == nullptr || !document->ownsNode(node))) {
      foreign = true;
      break;
    }
  }
  if (foreign) {
    buildRuntimeTree(false);
    return;
  }
  // The document node itself (NodeType::Document) triggers a full rebuild so changes to
  // PAGXDocument::width/height are reflected in the root runtime layer. Must be checked AFTER
  // the foreign-node path above so a Document node from an external document does not bypass
  // the foreign rebuild branch.
  for (auto* node : dirtyNodes) {
    if (node != nullptr && node->nodeType() == NodeType::Document) {
      buildRuntimeTree(false);
      return;
    }
  }
  if (!dirtyNodes.empty() && _rootComposition != nullptr) {
    if (!ValidateSceneChannels(document.get())) {
      return;
    }
    // The root composition has no source Composition node (it represents the document body), so the
    // ancestor path begins empty. refreshNodes pushes each child composition's source as it
    // descends.
    std::unordered_set<const Node*> dirtySet(dirtyNodes.begin(), dirtyNodes.end());
    std::unordered_set<const Composition*> visited = {};
    _rootComposition->refreshNodes(dirtyNodes, dirtySet, visited);
    // refreshNodes may have replaced a binding's textHolders (RefreshLayerInPlace moves a fresh
    // binding in and back out, rebuilding its holder vector), and syncChildren /
    // refreshPlainContainerChildren can add or remove child compositions. Re-collect the flat list
    // from the current tree so flushTextHolders / hasContentChanged stay consistent with the
    // binding state.
    collectTextHolders();
    // An incremental refresh adds or removes layers, changing binding membership in place without
    // recreating the reused timelines or their binding. Mark every timeline's resolved target cache
    // stale so the next apply() re-resolves; no other signal covers this case. Top-level
    // PAGAnimation instances (held in instantiatedTimelines with a lazily-resolved root binding) are
    // marked separately.
    _rootComposition->markTimelineTargetsDirty();
    for (auto& entry : instantiatedTimelines) {
      if (entry.second == nullptr) {
        continue;
      }
      if (entry.second->type() == TimelineType::Animation) {
        static_cast<PAGAnimation*>(entry.second.get())->targetsDirty = true;
      } else if (entry.second->type() == TimelineType::StateMachine) {
        static_cast<PAGStateMachine*>(entry.second.get())->markInternalTargetsDirty();
      }
    }
  }
  // Declaration validation applies to every semantic notification, even when the collapsed Layer
  // set is empty (for example an Image used only by a ViewModel default has no owning Layer). A
  // render-only leaf batch reuses the last Valid result instead of scanning the document and the
  // whole authored layer tree again.
  if (canReuseOutputViewValidation(reportedDirty, layoutChanged)) {
    ++outputViewValidationReuses;
  } else {
    resolveOutputTarget();
  }
  // Reset every timeline only when a timeline node changed. Timelines (Animation drivers and the
  // state machines that play them) can share targets and cross-reference, so the whole timeline
  // tree is rebuilt rather than patched in place; a removed animation or state machine then simply
  // produces no timeline, and structural edits to a state machine (added/removed states,
  // transitions, inputs) drop the stale instance instead of running off dangling pointers. Edits
  // that do not touch a timeline node leave playback untouched.
  bool timelineDirty = false;
  for (auto* node : dirtyNodes) {
    if (node == nullptr) {
      continue;
    }
    auto type = node->nodeType();
    if (type == NodeType::Animation || type == NodeType::AnimationObject ||
        type == NodeType::Channel || type == NodeType::StateMachine ||
        type == NodeType::StateRegion || type == NodeType::State ||
        type == NodeType::StateTransition || type == NodeType::TransitionCondition ||
        type == NodeType::StateMachineInput) {
      timelineDirty = true;
      break;
    }
  }
  if (timelineDirty) {
    if (_rootComposition != nullptr) {
      _rootComposition->resetTimelines();
    }
    instantiatedTimelines.clear();
  } else if (_rootComposition != nullptr) {
    // RefreshLayerInPlace reset the rebuilt layers' runtime channels to their node defaults. The
    // per-frame updateDataBinds restores ViewModel-bound channels, but timeline-driven channels
    // recover only on the next apply(). When playback is paused no advance/apply happens, so an
    // animated property (e.g. a Channel-driven x) would snap back to its static layout value until
    // playback resumes. Re-apply the timelines at their current position here (apply without
    // advancing) so the rebuilt targets are re-resolved (targetsDirty was set above) and written
    // back immediately. resetTimelines() above already covers the timelineDirty case.
    // Only the timelines that can write to a refreshed layer need re-applying, so the replay is
    // filtered instead of walking the whole tree: an edit to a non-animated property (text, color,
    // name) otherwise re-resolves and rewrites every animation channel in the document, which is a
    // full frame of work per keystroke on a large document. Compositions whose binding covers none of
    // the dirty nodes drop out first, then each surviving animation is narrowed by its resolved
    // targets, so a sibling layer that animation does not drive is skipped as well.
    std::unordered_set<const Node*> dirtySet(dirtyNodes.begin(), dirtyNodes.end());
    TimelineReplayAccess access = {&PAGComposition::binding, &PAGComposition::timelines,
                                   &PAGAnimation::resolvedTargets,
                                   &PAGComposition::CollectChildCompositions};
    ApplyTimelinesForDirtyNodes(_rootComposition.get(), access, dirtySet);
    // Top-level PAGAnimation and PAGStateMachine instances live in instantiatedTimelines, not
    // inside the root composition subtree, so the walk above does not reach them. Re-apply them at
    // their current position so an animated property on a top-level timeline (e.g. slidingBar's x,
    // or a state machine's active-state channels) is written back immediately while paused;
    // otherwise it would snap back to its static layout value until the next tick, which only fires
    // while playing. They resolve against the root binding, so the same coverage test applies.
    if (BindingCoversDirtyNodes(_rootComposition->binding.get(), dirtySet)) {
      for (auto& entry : instantiatedTimelines) {
        if (entry.second != nullptr &&
            TimelineCanTargetDirtyNodes(entry.second.get(), access.targets, dirtySet)) {
          entry.second->apply();
        }
      }
    }
  }
}

RuntimeBinding* PAGScene::mutableBinding() {
  return _rootComposition != nullptr ? _rootComposition->binding.get() : nullptr;
}

tgfx::DisplayList* PAGScene::getDisplayListForOptions() const {
  return displayList.get();
}

bool PAGScene::hasContentChanged() const {
  if (displayList == nullptr) {
    return false;
  }
  // A pending TextHolder reshape (ViewModel/Animation drove a text-shaping channel) has not yet
  // touched the tgfx objects — flush runs inside Record(). Without this check the dirty gate would
  // skip the frame and the reshape would never reach the screen. The flat `textHolders` list is
  // iterated directly so the common case (no text reshape in the document) costs only a vector
  // size check.
  for (const auto& holder : textHolders) {
    if (holder != nullptr && holder->isDirty()) {
      return true;
    }
  }
  if (outputViewStatus != OutputViewStatus::None) {
    return outputViewDirty;
  }
  return wholeCanvasRedrawPending || displayList->hasContentChanged();
}

std::unique_ptr<tgfx::Recording> Record(tgfx::Context* context,
                                        const std::shared_ptr<PAGScene>& scene,
                                        const std::shared_ptr<PAGSurface>& surface,
                                        bool autoClear) {
  if (scene == nullptr || context == nullptr || surface == nullptr) {
    return nullptr;
  }
  scene->flushDataBinds();
  scene->flushTextHolders();
  if (!scene->renderTo(surface, context, autoClear)) {
    return nullptr;
  }
  auto recording = context->flush();
  return recording;
}

Rect PAGScene::boundsInSurface(const std::shared_ptr<PAGLayer>& pagLayer, bool tight) const {
  // getGlobalBounds' conservative envelope semantics are part of its published contract (existing
  // callers such as the wechat view's LRU eviction scoring and getImageBounds binding rely on it),
  // while editor-selection rects want tight bounds that hug the visible content. The two variants
  // share the prologue but not the bounds source, so improving selection outlines never changes
  // what existing hosts observe.
  if (pagLayer == nullptr || pagLayer->runtimeLayer == nullptr) {
    return {};
  }
  auto scene = pagLayer->rootScene.lock();
  if (scene.get() != this) {
    return {};
  }
  auto* rootLayer = _rootComposition != nullptr ? _rootComposition->runtimeLayer.get() : nullptr;
  tgfx::Rect rootBounds = {};
  if (tight) {
    // Tight bounds clipped to the layer's own scrollRect window, so selection outlines hug the
    // visible content (per-glyph extents for text) instead of the conservative content envelope.
    // The raster-bound helper rejects non-finite or oversized extents with an empty rect.
    rootBounds = ComputeRasterizedLayerBoundsInSpace(pagLayer->runtimeLayer, rootLayer);
  } else {
    rootBounds = pagLayer->runtimeLayer->getBounds(rootLayer);
  }
  Matrix rootToSurface = {};
  rootToSurfaceMatrix(&rootToSurface);
  auto surfaceBounds = ToTGFX(rootToSurface).mapRect(rootBounds);
  return FromTGFX(surfaceBounds);
}

Rect PAGScene::getTightGlobalBounds(const std::shared_ptr<PAGLayer>& pagLayer) const {
  return boundsInSurface(pagLayer, true);
}

bool PAGScene::hasSpawnedTimelines() const {
  if (_rootComposition == nullptr) {
    return false;
  }
  // The root spawns no timelines itself, and compositions can be nested under plain layers, so the
  // whole runtime tree has to be visited rather than just the root's direct children.
  std::vector<std::shared_ptr<PAGLayer>> pending = {_rootComposition};
  while (!pending.empty()) {
    auto layer = pending.back();
    pending.pop_back();
    if (layer == nullptr) {
      continue;
    }
    if (layer->layerType() == LayerType::Composition &&
        static_cast<PAGComposition*>(layer.get())->hasTimelines()) {
      return true;
    }
    const auto& children = layer->getChildren();
    pending.insert(pending.end(), children.begin(), children.end());
  }
  return false;
}

}  // namespace pagx
