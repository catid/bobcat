// SPDX-License-Identifier: BSD-3-Clause
// Fixed-size priority queue for the bounded best-first trial. Absolute
// assignments are reconstructed from the parent chain once per batch.
struct Queue {
    struct Node {
        int cost;
        Id pos, prev;
    } nodes[2049];
    Id heap[1026], last[32];
    int used, size;
    bool before(int i, int j) const {
        return nodes[i].cost < nodes[j].cost || (nodes[i].cost == nodes[j].cost && i < j);
    }
    void push(int parent, int pos, int cost, int llr) {
        if (used >= 2048)
            return;
        for (int s : {-1, 1}) {
            int charge = mag(llr) > 64 ? 0 : max(0, 178 - 8 * mag(llr));
            int idx = ++used;
            nodes[idx] = {cost + charge + 23 * max(0, -s * llr), Id(pos), Id(parent)};
            int t = ++size;
            for (; t > 1 && before(idx, heap[t / 2]); t /= 2)
                heap[t] = heap[t / 2];
            heap[t] = Id(idx);
        }
    }
    int pop() {
        int k = 1, root = heap[k], tail = heap[size--];
        while (k * 2 <= size) {
            int j = k * 2;
            if (j < size && before(heap[j + 1], heap[j]))
                j++;
            if (!before(heap[j], tail))
                break;
            heap[k] = heap[j];
            k = j;
        }
        heap[k] = Id(tail);
        return root;
    }
    void start(int hubs, const Id *roots, const Id *id, const S *prior) {
        used = size = 0;
        for (int d = 0; d < min(5, hubs); d++) {
            int parent[16]{};
            if (d)
                for (int j = 0; j < (1 << d); j++)
                    parent[j] = pop();
            for (int j = 0; j < (1 << d); j++)
                push(parent[j], roots[d], d ? nodes[parent[j]].cost : 0, prior[id[roots[d]]] / 8);
        }
    }
    void get(int l, Path &v) {
        v = {};
        int idx = size ? pop() : 0;
        last[l] = Id(idx);
        while (idx && v.depth < 32) {
            v.ids[v.depth] = nodes[idx].pos;
            v.bits |= unsigned(idx & 1) << v.depth++;
            idx = nodes[idx].prev;
        }
    }
} queue;
