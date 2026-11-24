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
//  by GLSL-PathTracer): it flattens ONE pointer-based Bvh into the node
//  array consumed by the osgVerse GPU path tracer, without the multi-BLAS/
//  TLAS scene structures of the original.

#pragma once

#ifndef BVH_TRANSLATOR_H
#define BVH_TRANSLATOR_H

#include <vector>
#include "bvh.h"

namespace RadeonRays
{
    class BvhTranslator
    {
    public:
        struct Node
        {
            Vec3 bboxmin;
            Vec3 bboxmax;
            // x: left child node index (internal) or first triangle index (leaf)
            // y: right child node index (internal) or number of triangles (leaf)
            // z: 0 internal, 1 leaf
            Vec3 LRLeaf;
        };

        // Flatten a single built Bvh. The triangle arrays must be laid out in
        // the order of bvh->GetIndices() so leaf LRLeaf.x addresses them.
        void Process(const Bvh* bvh);

        std::vector<Node> nodes;

    private:
        int curNode = 0;
        int ProcessNodes(const Bvh::Node* root);
    };
}

#endif // BVH_TRANSLATOR_H
