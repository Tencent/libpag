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

#include <memory>
#include <string>
#include <vector>
#include "pagx/PAGComposition.h"
#include "pagx/PAGImage.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/types/Data.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Data.h"
#include "tgfx/layers/vectors/ImagePattern.h"
#include "utils/ProjectPath.h"
#include "utils/TestUtils.h"

namespace pag {
namespace {

std::shared_ptr<pagx::Data> MakePAGXData(const std::string& xml) {
  return pagx::Data::MakeWithCopy(xml.data(), xml.size());
}

std::string MakeHostXML() {
  return "<pagx width=\"100\" height=\"100\">\n"
         "  <Layer id=\"slot\" composition=\"child.pagx\" width=\"50\" height=\"50\"/>\n"
         "  <Resources>\n"
         "    <Image id=\"own\" source=\"own.png\"/>\n"
         "  </Resources>\n"
         "</pagx>\n";
}

std::string MakeChildXML() {
  return "<pagx width=\"50\" height=\"50\">\n"
         "  <Layer id=\"childLayer\" width=\"50\" height=\"50\"/>\n"
         "  <Resources>\n"
         "    <Image id=\"childImg\" source=\"shared.png\"/>\n"
         "  </Resources>\n"
         "</pagx>\n";
}

std::string MakeVariantsXML() {
  return "<pagx width=\"100\" height=\"100\">\n"
         "  <Layer id=\"L\" width=\"100\" height=\"100\"/>\n"
         "  <Resources>\n"
         "    <Image id=\"img1\" source=\"hash:abc\"/>\n"
         "    <Image id=\"img2\" source=\"hash:abc\"/>\n"
         "    <Image id=\"img3\" source=\"hash:abc\"/>\n"
         "    <Image id=\"img4\" source=\"hash:abc\"/>\n"
         "    <Image id=\"legacy\" source=\"hash:abc#cc=1,0,0,0,0,0,0\"/>\n"
         "    <Image id=\"other\" source=\"hash:abcd\"/>\n"
         "  </Resources>\n"
         "</pagx>\n";
}

pagx::ImageNodeRef FindRefById(const std::vector<pagx::ImageNodeRef>& refs, const std::string& id) {
  for (const auto& ref : refs) {
    if (ref.image != nullptr && ref.image->id == id) {
      return ref;
    }
  }
  return {};
}

// Loads the host document with its external child document resolved.
std::shared_ptr<pagx::PAGXDocument> MakeHostWithChild() {
  auto doc = pagx::PAGXImporter::FromXML(MakeHostXML());
  if (doc == nullptr) {
    return nullptr;
  }
  if (!doc->loadFileData("child.pagx", MakePAGXData(MakeChildXML()))) {
    return nullptr;
  }
  return doc;
}

}  // namespace

/**
 * Test case: getImageNodes() enumerates Image nodes of the document and of its resolved external
 * documents, and every entry reports the document that owns it so a caller can route the edit.
 */
PAGX_TEST(PAGXImageNodeTest, GetImageNodesReportsOwnerAcrossExternalDocuments) {
  auto doc = MakeHostWithChild();
  ASSERT_TRUE(doc != nullptr);
  auto* slot = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slot != nullptr);
  ASSERT_TRUE(slot->externalDoc != nullptr);

  auto refs = doc->getImageNodes();
  ASSERT_EQ(refs.size(), 2u);
  auto ownRef = FindRefById(refs, "own");
  auto childRef = FindRefById(refs, "childImg");
  ASSERT_TRUE(ownRef.image != nullptr);
  ASSERT_TRUE(childRef.image != nullptr);
  EXPECT_EQ(ownRef.owner, doc.get());
  EXPECT_EQ(childRef.owner, slot->externalDoc.get());

  auto ownPathRefs = doc->getImageNodesByFilePath("own.png");
  ASSERT_EQ(ownPathRefs.size(), 1u);
  EXPECT_EQ(ownPathRefs[0].image, ownRef.image);
  EXPECT_EQ(ownPathRefs[0].owner, doc.get());

  auto childPathRefs = doc->getImageNodesByFilePath("shared.png");
  ASSERT_EQ(childPathRefs.size(), 1u);
  EXPECT_EQ(childPathRefs[0].image, childRef.image);
  EXPECT_EQ(childPathRefs[0].owner, slot->externalDoc.get());
}

/**
 * Test case: getImageNodesByFilePath() matches the path exactly, so variants that share one
 * resource all match while a legacy parameter suffix is a different path.
 */
PAGX_TEST(PAGXImageNodeTest, GetImageNodesByFilePathGroupsVariantsSharingOnePath) {
  auto doc = pagx::PAGXImporter::FromXML(MakeVariantsXML());
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty()) << "Unexpected errors: " << doc->errors.front();

  auto all = doc->getImageNodes();
  ASSERT_EQ(all.size(), 6u);
  for (const auto& ref : all) {
    EXPECT_EQ(ref.owner, doc.get());
  }

  auto variants = doc->getImageNodesByFilePath("hash:abc");
  EXPECT_EQ(variants.size(), 4u);
  for (const auto& ref : variants) {
    EXPECT_EQ(ref.image->filePath, "hash:abc");
  }

  auto legacy = doc->getImageNodesByFilePath("hash:abc#cc=1,0,0,0,0,0,0");
  ASSERT_EQ(legacy.size(), 1u);
  EXPECT_EQ(legacy[0].image->id, "legacy");

  EXPECT_TRUE(doc->getImageNodesByFilePath("hash:ab").empty());
  EXPECT_EQ(doc->getImageNodesByFilePath("hash:abcd").size(), 1u);
  EXPECT_TRUE(doc->getImageNodesByFilePath("").empty());
}

/**
 * Test case: one loadImages() call updates nodes owned by different documents of the same
 * external composition chain.
 */
PAGX_TEST(PAGXImageNodeTest, LoadImagesAppliesPayloadsAcrossDocumentsInOneCall) {
  auto doc = MakeHostWithChild();
  ASSERT_TRUE(doc != nullptr);

  auto refs = doc->getImageNodes();
  ASSERT_EQ(refs.size(), 2u);
  auto ownRef = FindRefById(refs, "own");
  auto childRef = FindRefById(refs, "childImg");
  ASSERT_TRUE(ownRef.image != nullptr);
  ASSERT_TRUE(childRef.image != nullptr);
  ASSERT_TRUE(childRef.owner != nullptr);
  EXPECT_NE(childRef.owner, doc.get());

  auto hostImage =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/imageReplacement.png"));
  auto childImage =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(hostImage != nullptr);
  ASSERT_TRUE(childImage != nullptr);

  std::vector<pagx::ImageRuntimePayload> payloads = {};
  payloads.push_back({ownRef.owner, ownRef.image, hostImage});
  payloads.push_back({childRef.owner, childRef.image, childImage});
  EXPECT_TRUE(doc->loadImages(payloads));

  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(ownRef.image), hostImage);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(childRef.image), childImage);
}

/**
 * Test case: a batch containing an invalid payload is rejected as a whole, leaving the valid
 * payloads' nodes untouched.
 */
PAGX_TEST(PAGXImageNodeTest, LoadImagesRejectsInvalidPayloadWithoutSideEffects) {
  auto doc = pagx::PAGXImporter::FromXML(MakeVariantsXML());
  ASSERT_TRUE(doc != nullptr);
  auto* img1 = doc->findNode<pagx::Image>("img1");
  auto* img2 = doc->findNode<pagx::Image>("img2");
  ASSERT_TRUE(img1 != nullptr);
  ASSERT_TRUE(img2 != nullptr);

  auto baseline =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/imageReplacement.png"));
  auto replacement =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(baseline != nullptr);
  ASSERT_TRUE(replacement != nullptr);
  ASSERT_TRUE(doc->loadImage(img1, baseline));
  ASSERT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(img1), baseline);

  std::vector<pagx::ImageRuntimePayload> noOwner = {};
  noOwner.push_back({doc.get(), img1, replacement});
  noOwner.push_back({nullptr, img2, replacement});
  EXPECT_FALSE(doc->loadImages(noOwner));
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(img1), baseline);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(img2), nullptr);

  std::vector<pagx::ImageRuntimePayload> noImage = {};
  noImage.push_back({doc.get(), img1, replacement});
  noImage.push_back({doc.get(), nullptr, replacement});
  EXPECT_FALSE(doc->loadImages(noImage));
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(img1), baseline);

  auto other = pagx::PAGXDocument::Make(10, 10);
  std::vector<pagx::ImageRuntimePayload> foreignOwner = {};
  foreignOwner.push_back({doc.get(), img1, replacement});
  foreignOwner.push_back({other.get(), img2, replacement});
  EXPECT_FALSE(doc->loadImages(foreignOwner));
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(img1), baseline);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(img2), nullptr);
}

/**
 * Test case: an empty runtime image clears the node so it falls back to its own data, and an
 * empty batch is accepted without touching anything.
 */
PAGX_TEST(PAGXImageNodeTest, LoadImagesClearsRuntimeImageWithEmptyPayload) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"L\" width=\"100\" height=\"100\">\n"
      "    <Rectangle width=\"100\" height=\"100\"/>\n"
      "    <Fill>\n"
      "      <ImagePattern id=\"pat\" image=\"avatar.png\"/>\n"
      "    </Fill>\n"
      "  </Layer>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  auto tgfxData =
      tgfx::Data::MakeFromFile(ProjectPath::Absolute("resources/apitest/imageReplacement.png"));
  ASSERT_TRUE(tgfxData != nullptr);
  auto imageData = pagx::Data::MakeWithCopy(tgfxData->data(), tgfxData->size());
  ASSERT_TRUE(doc->loadFileData("avatar.png", imageData));

  auto refs = doc->getImageNodesByFilePath("avatar.png");
  ASSERT_EQ(refs.size(), 1u);
  ASSERT_TRUE(refs[0].image->data != nullptr);

  auto hostImage =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(hostImage != nullptr);
  std::vector<pagx::ImageRuntimePayload> payloads = {};
  payloads.push_back({refs[0].owner, refs[0].image, hostImage});
  ASSERT_TRUE(doc->loadImages(payloads));
  ASSERT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image), hostImage);

  std::vector<pagx::ImageRuntimePayload> clear = {};
  clear.push_back({refs[0].owner, refs[0].image, nullptr});
  EXPECT_TRUE(doc->loadImages(clear));
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image), nullptr);
  EXPECT_TRUE(refs[0].image->data != nullptr);

  EXPECT_TRUE(doc->loadImages({}));
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image), nullptr);
}

/**
 * Test case: loadImage() walks the external composition chain to find the owning document, so a
 * caller holding only the root document can still inject into a child document's node.
 */
PAGX_TEST(PAGXImageNodeTest, LoadImageResolvesOwnerAcrossExternalChain) {
  auto doc = MakeHostWithChild();
  ASSERT_TRUE(doc != nullptr);
  auto refs = doc->getImageNodes();
  auto childRef = FindRefById(refs, "childImg");
  ASSERT_TRUE(childRef.image != nullptr);
  ASSERT_TRUE(childRef.owner != nullptr);

  auto firstImage =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/imageReplacement.png"));
  auto secondImage =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(firstImage != nullptr);
  ASSERT_TRUE(secondImage != nullptr);

  EXPECT_TRUE(doc->loadImage(childRef.image, firstImage));
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(childRef.image), firstImage);

  auto other = pagx::PAGXDocument::Make(10, 10);
  EXPECT_FALSE(other->loadImage(childRef.image, secondImage));
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(childRef.image), firstImage);

  EXPECT_FALSE(doc->loadImage(nullptr, secondImage));
}

/**
 * Test case: loadImageById() only searches this document's own id index, not the external chain.
 */
PAGX_TEST(PAGXImageNodeTest, LoadImageByIdUsesThisDocumentIndexOnly) {
  auto doc = MakeHostWithChild();
  ASSERT_TRUE(doc != nullptr);

  auto hostImage =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/imageReplacement.png"));
  ASSERT_TRUE(hostImage != nullptr);

  EXPECT_TRUE(doc->loadImageById("own", hostImage));
  auto* own = doc->findNode<pagx::Image>("own");
  ASSERT_TRUE(own != nullptr);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(own), hostImage);

  EXPECT_FALSE(doc->loadImageById("childImg", hostImage));
  EXPECT_FALSE(doc->loadImageById("missing", hostImage));
  EXPECT_FALSE(doc->loadImageById("slot", hostImage));
}

/**
 * Test case: injecting into a node owned by an external composition document refreshes the runtime
 * image inside the parent scene, which requires the image cache of the sub-document to be
 * invalidated as well.
 */
PAGX_TEST(PAGXImageNodeTest, ExternalDocumentInjectionRefreshesScene) {
  std::string childXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"childLayer\" width=\"100\" height=\"100\">\n"
      "    <Rectangle width=\"100\" height=\"100\"/>\n"
      "    <Fill>\n"
      "      <ImagePattern id=\"childPat\" image=\"child.png\"/>\n"
      "    </Fill>\n"
      "  </Layer>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(MakeHostXML());
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->loadFileData("child.pagx", MakePAGXData(childXML)));
  auto* slot = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slot != nullptr);
  ASSERT_TRUE(slot->externalDoc != nullptr);
  auto* childDoc = slot->externalDoc.get();
  auto* pattern = childDoc->findNode<pagx::ImagePattern>("childPat");
  ASSERT_TRUE(pattern != nullptr);
  ASSERT_TRUE(pattern->image != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* slotComposition =
      static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get());
  ASSERT_TRUE(slotComposition != nullptr);
  ASSERT_TRUE(slotComposition->binding != nullptr);

  auto hostImage =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(hostImage != nullptr);
  auto expectedTgfx = pagx::LayerBuilder::GetTGFXImage(hostImage);
  ASSERT_TRUE(expectedTgfx != nullptr);
  EXPECT_TRUE(doc->loadImage(pattern->image, hostImage));

  auto* refreshedComposition =
      static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get());
  ASSERT_TRUE(refreshedComposition != nullptr);
  ASSERT_TRUE(refreshedComposition->binding != nullptr);
  auto tgfxPattern = refreshedComposition->binding->get<tgfx::ImagePattern>(pattern);
  ASSERT_TRUE(tgfxPattern != nullptr);
  ASSERT_TRUE(tgfxPattern->image() != nullptr);
  EXPECT_EQ(tgfxPattern->image()->width(), expectedTgfx->width());
  EXPECT_EQ(tgfxPattern->image()->height(), expectedTgfx->height());
}

/**
 * Test case: loadImages() reaches a live scene, which renders the injected image instead of the
 * one referenced by the document.
 */
PAGX_TEST(PAGXImageNodeTest, LoadImagesRefreshesLiveScene) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"L\" width=\"100\" height=\"100\">\n"
      "    <Rectangle width=\"100\" height=\"100\"/>\n"
      "    <Fill>\n"
      "      <ImagePattern id=\"pat\" image=\"avatar.png\"/>\n"
      "    </Fill>\n"
      "  </Layer>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  auto* pattern = doc->findNode<pagx::ImagePattern>("pat");
  ASSERT_TRUE(pattern != nullptr);
  ASSERT_TRUE(pattern->image != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto hostImage =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(hostImage != nullptr);
  auto expectedTgfx = pagx::LayerBuilder::GetTGFXImage(hostImage);
  ASSERT_TRUE(expectedTgfx != nullptr);

  std::vector<pagx::ImageRuntimePayload> payloads = {};
  payloads.push_back({doc.get(), pattern->image, hostImage});
  ASSERT_TRUE(doc->loadImages(payloads));

  auto tgfxPattern = scene->rootComposition()->binding->get<tgfx::ImagePattern>(pattern);
  ASSERT_TRUE(tgfxPattern != nullptr);
  ASSERT_TRUE(tgfxPattern->image() != nullptr);
  EXPECT_EQ(tgfxPattern->image()->width(), expectedTgfx->width());
  EXPECT_EQ(tgfxPattern->image()->height(), expectedTgfx->height());
}

}  // namespace pag
