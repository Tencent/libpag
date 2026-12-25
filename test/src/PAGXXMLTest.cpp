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

#include <limits>
#include "gtest/gtest.h"
#include "pagx/xml/XMLBuilder.h"

namespace pag {

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, ConstructorBoundsInitialReserve) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = 8;
  pagx::XMLBuilder builder(false, 2, 0, std::numeric_limits<size_t>::max(), budget);
  EXPECT_FALSE(builder.failed());
  EXPECT_LT(builder._buf.capacity(), 4096u);
  builder.addRawContent("12345678");
  EXPECT_EQ(builder._buf.size(), 8u);
  builder.addRawContent("9");
  EXPECT_TRUE(builder.failed());
  EXPECT_EQ(builder._buf, "12345678");
  EXPECT_TRUE(builder.release().empty());
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, TextEscapeExpansionIsCheckedBeforeWrite) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = 4;
  pagx::XMLBuilder builder(false, 2, 0, 0, budget);
  auto capacity = builder._buf.capacity();
  builder.addTextContent("&");
  EXPECT_TRUE(builder.failed());
  EXPECT_TRUE(builder._buf.empty());
  EXPECT_EQ(builder._buf.capacity(), capacity);
  EXPECT_TRUE(builder.release().empty());

  auto exactBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  exactBudget->maxOutputBytes = 13;
  pagx::XMLBuilder exact(false, 2, 0, 0, exactBudget);
  exact.addTextContent("&<>");
  EXPECT_FALSE(exact.failed());
  EXPECT_EQ(exact.release(), "&amp;&lt;&gt;");
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, AttributeEscapeExpansionIsCheckedBeforeWrite) {
  std::string value = "\"&<'\n\r\t>";
  std::string escaped = "&quot;&amp;&lt;&apos;&#10;&#13;&#9;>";
  auto expected = "<e a=\"" + escaped + "\"/>";
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = expected.size();
  pagx::XMLBuilder exact(false, 2, 0, 0, budget);
  exact.openElement("e").addRequiredAttribute("a", value).closeElementSelfClosing();
  EXPECT_FALSE(exact.failed());
  EXPECT_EQ(exact.release(), expected);

  auto shortBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  shortBudget->maxOutputBytes = expected.size() - 3;
  pagx::XMLBuilder shortBuilder(false, 2, 0, 0, shortBudget);
  shortBuilder.openElement("e").addRequiredAttribute("a", value.c_str());
  EXPECT_TRUE(shortBuilder.failed());
  EXPECT_EQ(shortBuilder._buf, "<e");
  EXPECT_EQ(shortBuilder._tags.size(), 1u);
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, IndentationIsCheckedBeforeAllocation) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = 128;
  pagx::XMLBuilder builder(true, std::numeric_limits<int>::max(), std::numeric_limits<int>::max(),
                           0, budget);
  auto capacity = builder._buf.capacity();
  builder.openElement("e");
  EXPECT_TRUE(builder.failed());
  EXPECT_TRUE(builder._buf.empty());
  EXPECT_TRUE(builder._tags.empty());
  EXPECT_EQ(builder._buf.capacity(), capacity);
  EXPECT_EQ(budget->generatedElements, 0u);

  auto incrementBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  pagx::XMLBuilder increment(true, 0, std::numeric_limits<int>::max(), 0, incrementBudget);
  increment.openElement("e").closeElementStart();
  EXPECT_TRUE(increment.failed());
  EXPECT_EQ(increment._buf, "<e");
  EXPECT_EQ(increment._indent, std::numeric_limits<int>::max());

  auto negativeBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  pagx::XMLBuilder negative(true, -1, 0, 0, negativeBudget);
  EXPECT_TRUE(negative.failed());
  EXPECT_TRUE(negative._buf.empty());
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, TagDepthFailureDoesNotPushAnotherTag) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxTagDepth = 2;
  pagx::XMLBuilder builder(false, 2, 0, 0, budget);
  builder.openElement("a").closeElementStart().openElement("b").closeElementStart();
  auto before = builder._buf;
  auto capacity = builder._tags.capacity();
  builder.openElement("c");
  EXPECT_TRUE(builder.failed());
  EXPECT_EQ(builder._buf, before);
  EXPECT_EQ(builder._tags.size(), 2u);
  EXPECT_EQ(builder._tags.capacity(), capacity);
  EXPECT_EQ(budget->generatedElements, 2u);
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, GeneratedElementsAndFailureAreShared) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxGeneratedElements = 3;
  pagx::XMLBuilder left(false, 2, 0, 0, budget);
  pagx::XMLBuilder right(false, 2, 0, 0, budget);
  left.openElement("a").closeElementStart();
  right.openElement("b").closeElementSelfClosing();
  left.openElement("c").closeElementSelfClosing();
  EXPECT_EQ(budget->generatedElements, 3u);
  auto leftBefore = left._buf;
  auto rightBefore = right._buf;
  right.openElement("d");
  EXPECT_TRUE(left.failed());
  EXPECT_TRUE(right.failed());
  EXPECT_EQ(right._buf, rightBefore);
  left.openElement("e").addTextContent("large").closeElement();
  EXPECT_EQ(left._buf, leftBefore);
  EXPECT_EQ(left._tags.size(), 1u);
  EXPECT_EQ(budget->generatedElements, 3u);
  EXPECT_TRUE(left.release().empty());
  EXPECT_TRUE(right.release().empty());
}
#endif

TEST(PAGXXMLTest, FragmentMergeDoesNotDoubleCountBytesOrElements) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = 15;
  budget->maxGeneratedElements = 3;
  pagx::XMLBuilder left(false, 2, 0, 0, budget);
  pagx::XMLBuilder right(false, 2, 0, 0, budget);
  pagx::XMLBuilder root(false, 2, 0, 0, budget);
  left.openElement("a").closeElementSelfClosing();
  right.openElement("b").closeElementSelfClosing();
  root.openElement("r").closeElementStart();
  root.addRawContent(left.release()).addRawContent(right.release()).closeElement();
  EXPECT_FALSE(budget->failed);
  EXPECT_EQ(budget->generatedElements, 3u);
  EXPECT_EQ(root.release(), "<r><a/><b/></r>");
}

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, FinalFragmentMergeStillChecksTheDestinationLimit) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = 14;
  pagx::XMLBuilder body(false, 2, 0, 0, budget);
  pagx::XMLBuilder root(false, 2, 0, 0, budget);
  body.openElement("a").closeElementSelfClosing().openElement("b").closeElementSelfClosing();
  root.openElement("r").closeElementStart().addRawContent(body.release());
  auto before = root._buf;
  root.closeElement();
  EXPECT_TRUE(budget->failed);
  EXPECT_EQ(root._buf, before);
  EXPECT_EQ(root._tags.size(), 1u);
  EXPECT_EQ(budget->generatedElements, 3u);
  EXPECT_TRUE(root.release().empty());
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, DeclarationCommentAndRawLinesIncludeAllFormattingBytes) {
  auto declarationBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  declarationBudget->maxOutputBytes = 16;
  pagx::XMLBuilder declaration(true, 2, 0, 0, declarationBudget);
  declaration.appendDeclaration(true);
  EXPECT_TRUE(declaration.failed());
  EXPECT_TRUE(declaration._buf.empty());

  auto commentBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  commentBudget->maxOutputBytes = 12;
  pagx::XMLBuilder comment(true, 2, 1, 0, commentBudget);
  comment.writeComment("x");
  EXPECT_TRUE(comment.failed());
  EXPECT_TRUE(comment._buf.empty());

  auto lineBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  lineBudget->maxOutputBytes = 7;
  pagx::XMLBuilder lines(true, 2, 1, 0, lineBudget);
  lines.writeRawLine("a\nb");
  EXPECT_TRUE(lines.failed());
  EXPECT_TRUE(lines._buf.empty());

  auto exactBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  exactBudget->maxOutputBytes = 8;
  pagx::XMLBuilder exact(true, 2, 1, 0, exactBudget);
  exact.writeRawLine("a\nb");
  EXPECT_FALSE(exact.failed());
  EXPECT_EQ(exact.release(), "  a\n  b\n");
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, ClosingMethodsAreCheckedBeforeStateChanges) {
  auto selfBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  selfBudget->maxOutputBytes = 3;
  pagx::XMLBuilder self(false, 2, 0, 0, selfBudget);
  self.openElement("e").closeElementSelfClosing();
  EXPECT_TRUE(self.failed());
  EXPECT_EQ(self._buf, "<e");
  EXPECT_EQ(self._tags.size(), 1u);

  auto textBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  textBudget->maxOutputBytes = 11;
  pagx::XMLBuilder text(false, 2, 0, 0, textBudget);
  text.openElement("e").closeElementWithText("&");
  EXPECT_TRUE(text.failed());
  EXPECT_EQ(text._buf, "<e");
  EXPECT_EQ(text._tags.size(), 1u);

  auto startBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  startBudget->maxOutputBytes = 2;
  pagx::XMLBuilder start(true, 0, 0, 0, startBudget);
  start.openElement("e").closeElementStart();
  EXPECT_TRUE(start.failed());
  EXPECT_EQ(start._buf, "<e");
  EXPECT_EQ(start._indent, 0);
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, FailedBuilderNeverGrowsAgain) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = 4;
  pagx::XMLBuilder builder(false, 2, 0, 0, budget);
  builder.openElement("e").addRawContent("123");
  ASSERT_TRUE(builder.failed());
  auto before = builder._buf;
  auto tags = builder._tags;
  auto capacity = builder._buf.capacity();
  auto tagCapacity = builder._tags.capacity();
  builder.appendDeclaration()
      .openElement("another")
      .addRequiredAttribute("a", "&")
      .addRequiredAttribute("b", std::string("&"))
      .addRequiredAttribute("c", 1)
      .addRequiredAttribute("d", int64_t{1})
      .addRequiredAttribute("e", 1.0f)
      .addAttribute("f", true)
      .addAttribute("g", 1)
      .addAttribute("h", int64_t{1})
      .addAttribute("i", 1.0f)
      .addOptionalAttribute("j", 1)
      .addAttributeIfNonZero("k", 1)
      .addDimensionAttribute("l", 1, 50)
      .closeElementStart()
      .closeElementSelfClosing()
      .closeElement()
      .closeElementWithText("&")
      .addTextContent("&")
      .addRawContent("raw")
      .writeRawLine("a\nb")
      .writeComment("comment");
  EXPECT_EQ(builder._buf, before);
  EXPECT_EQ(builder._tags, tags);
  EXPECT_EQ(builder._buf.capacity(), capacity);
  EXPECT_EQ(builder._tags.capacity(), tagCapacity);
  EXPECT_EQ(budget->generatedElements, 1u);
  EXPECT_TRUE(builder.release().empty());
  EXPECT_EQ(builder._buf, before);
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, ByteAndElementAccountingRejectsOverflow) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->generatedElements = std::numeric_limits<size_t>::max() - 1;
  pagx::XMLBuilder builder(false, 2, 0, 0, budget);
  builder.openElement("e").closeElementSelfClosing();
  EXPECT_EQ(budget->generatedElements, std::numeric_limits<size_t>::max());
  auto before = builder._buf;
  builder.openElement("another");
  EXPECT_TRUE(builder.failed());
  EXPECT_EQ(builder._buf, before);
  EXPECT_EQ(budget->generatedElements, std::numeric_limits<size_t>::max());

  pagx::XMLBuilder bytes;
  size_t count = std::numeric_limits<size_t>::max();
  EXPECT_FALSE(bytes.addCount(count, 1));
  EXPECT_EQ(count, std::numeric_limits<size_t>::max());
  EXPECT_TRUE(bytes.failed());
  EXPECT_TRUE(bytes._buf.empty());
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, ZeroBudgetRejectsWritesWithoutInitialAllocation) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = 0;
  budget->maxGeneratedElements = 0;
  budget->maxTagDepth = 0;
  pagx::XMLBuilder builder(false, 2, 0, std::numeric_limits<size_t>::max(), budget);
  EXPECT_FALSE(builder.failed());
  EXPECT_LT(builder._buf.capacity(), 4096u);
  EXPECT_EQ(builder._tags.capacity(), 0u);
  builder.openElement("e");
  EXPECT_TRUE(builder.failed());
  EXPECT_TRUE(builder._buf.empty());
  EXPECT_TRUE(builder._tags.empty());
  EXPECT_EQ(budget->generatedElements, 0u);

  pagx::XMLBuilder failedSession(false, 2, 0, std::numeric_limits<size_t>::max(), budget);
  EXPECT_TRUE(failedSession.failed());
  EXPECT_LT(failedSession._buf.capacity(), 4096u);
  EXPECT_EQ(failedSession._tags.capacity(), 0u);
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, NestedWritersInheritTheSameBudget) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = 8;
  budget->maxGeneratedElements = 1;
  pagx::XMLBuilder parent(false, 2, 0, 4096, budget);
  pagx::XMLBuilder child(false, 2, 0, 4096, parent.budget());
  EXPECT_EQ(child.budget(), budget);
  EXPECT_LT(child._buf.capacity(), 4096u);
  child.openElement("e").closeElementSelfClosing();
  EXPECT_EQ(budget->generatedElements, 1u);
  auto before = child._buf;
  parent.openElement("another");
  EXPECT_TRUE(parent.failed());
  EXPECT_TRUE(child.failed());
  child.openElement("more").addRawContent("more");
  EXPECT_EQ(child._buf, before);
  EXPECT_TRUE(child._tags.empty());
  EXPECT_TRUE(parent.release().empty());
  EXPECT_TRUE(child.release().empty());

  pagx::XMLBuilder ordinary;
  EXPECT_EQ(ordinary.budget(), nullptr);
}
#endif

TEST(PAGXXMLTest, EmptyOutputIsDistinguishedFromFailedOutput) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  budget->maxOutputBytes = 0;
  pagx::XMLBuilder empty(false, 2, 0, 4096, budget);
  EXPECT_TRUE(empty.release().empty());
  EXPECT_FALSE(empty.failed());
  EXPECT_FALSE(empty.budget()->failed);
  pagx::XMLBuilder child(false, 2, 0, 4096, empty.budget());
  child.addRawContent("x");
  EXPECT_TRUE(empty.release().empty());
  EXPECT_TRUE(empty.failed());
  EXPECT_TRUE(empty.budget()->failed);
}

#ifdef PAG_TEST_ACCESS_PRIVATE
TEST(PAGXXMLTest, DefaultBoundedTagDepthIs512) {
  auto budget = std::make_shared<pagx::XMLBuilder::Budget>();
  EXPECT_EQ(budget->maxTagDepth, 512u);
  pagx::XMLBuilder builder(false, 2, 0, 0, budget);
  for (int index = 0; index < 512; index++) {
    builder.openElement("e").closeElementStart();
  }
  EXPECT_FALSE(builder.failed());
  auto before = builder._buf;
  builder.openElement("overflow");
  EXPECT_TRUE(builder.failed());
  EXPECT_EQ(builder._buf, before);
  EXPECT_EQ(builder._tags.size(), 512u);
  EXPECT_EQ(budget->generatedElements, 512u);
}
#endif

TEST(PAGXXMLTest, OrdinaryPAGXAndPPTBuildersHaveNoSessionLimit) {
  pagx::XMLBuilder pagxBuilder(true);
  pagxBuilder.openElement("pagx")
      .addRequiredAttribute("width", 100)
      .addDimensionAttribute("height", 100, 50)
      .closeElementStart()
      .openElement("text")
      .closeElementWithText("&<>")
      .closeElement();
  EXPECT_FALSE(pagxBuilder.failed());
  EXPECT_EQ(pagxBuilder.release(),
            "<pagx width=\"100\" height=\"50%\">\n  <text>&amp;&lt;&gt;</text>\n</pagx>\n");

  pagx::XMLBuilder pptBuilder;
  std::string largeText(8192, 'x');
  for (int index = 0; index < 300; index++) {
    pptBuilder.openElement("a:p").closeElementStart();
  }
  pptBuilder.addTextContent(largeText);
  for (int index = 0; index < 300; index++) {
    pptBuilder.closeElement();
  }
  EXPECT_FALSE(pptBuilder.failed());
  auto ppt = pptBuilder.release();
  EXPECT_GT(ppt.size(), largeText.size());
  EXPECT_EQ(ppt.find(largeText), 1500u);
}

}  // namespace pag
