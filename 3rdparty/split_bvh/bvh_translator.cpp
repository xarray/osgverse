/**********************************************************************
Copyright (c) 2016 Advanced Micro Devices, Inc. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
********************************************************************/

//  Trimmed BLAS-only variant of the BvhTranslator from
//  https://github.com/GPUOpen-LibrariesAndSDKs/RadeonRays_SDK (as modified
//  by GLSL-PathTracer).

#include "bvh_translator.h"

namespace RadeonRays
{
    int BvhTranslator::ProcessNodes(const Bvh::Node* node)
    {
        bbox bb = node->bounds;

        nodes[curNode].bboxmin = bb.pmin;
        nodes[curNode].bboxmax = bb.pmax;
        nodes[curNode].LRLeaf.z = 0.0f;

        int index = curNode;

        if (node->type == Bvh::NodeType::kLeaf)
        {
            nodes[curNode].LRLeaf.x = float(node->startidx);
            nodes[curNode].LRLeaf.y = float(node->numprims);
            nodes[curNode].LRLeaf.z = 1.0f;
        }
        else
        {
            curNode++;
            nodes[index].LRLeaf.x = float(ProcessNodes(node->lc));
            curNode++;
            nodes[index].LRLeaf.y = float(ProcessNodes(node->rc));
        }
        return index;
    }

    void BvhTranslator::Process(const Bvh* bvh)
    {
        nodes.resize(size_t(bvh->m_nodecnt.load()));
        curNode = 0;
        ProcessNodes(bvh->m_root);
    }
}
