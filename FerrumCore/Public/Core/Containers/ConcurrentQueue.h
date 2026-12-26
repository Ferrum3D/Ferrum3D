#pragma once
#include <Core/Threading/SpinLock.h>
#include <mutex>

namespace FE
{
    //! @brief An intrusive first-in, first-out queue protected by a spin lock.
    //!
    //! Derive the elements from Node. The queue does not own the nodes, they must stay alive until they are dequeued.
    struct ConcurrentQueue final
    {
        //! @brief Base of the queue elements.
        struct Node
        {
            Node* m_next;
        };

        ConcurrentQueue() = default;

        //! @brief Add a node to the end of the queue.
        void Enqueue(Node* node)
        {
            std::lock_guard lock{ m_lock };
            node->m_next = nullptr;
            if (m_tail)
                m_tail->m_next = node;
            else
                m_head = node;
            m_tail = node;
        }

        //! @brief Add a node to the front of the queue, so that it is the next one to be dequeued.
        void PushFront(Node* node)
        {
            std::lock_guard lock{ m_lock };
            node->m_next = m_head;
            if (!m_head)
                m_tail = node;
            m_head = node;
        }

        //! @brief Remove the first node.
        //!
        //! @return The removed node or nullptr if the queue is empty.
        [[nodiscard]] Node* TryDequeue()
        {
            std::unique_lock lock{ m_lock };
            if (m_head)
            {
                Node* node = m_head;
                m_head = m_head->m_next;
                if (!m_head)
                    m_tail = nullptr;

                return node;
            }

            return nullptr;
        }

        //! @brief Check if the queue is empty. The result can be outdated by the time the function returns.
        [[nodiscard]] bool Empty() const
        {
            std::unique_lock lock{ m_lock };
            return m_head == nullptr;
        }

    private:
        Node* m_head = nullptr;
        Node* m_tail = nullptr;

        mutable Threading::SpinLock m_lock;
    };


    //! @brief An intrusive lock-free queue whose contents are taken all at once.
    //!
    //! Any number of threads can add nodes. Derive the elements from Node. The queue does not own the nodes.
    struct ConcurrentOnceConsumedQueue final
    {
        //! @brief Base of the queue elements.
        struct Node
        {
            Node* m_next;
        };

        //! @brief Add a node to the queue.
        void Enqueue(Node* node)
        {
            Node* currentTop = m_top.load(std::memory_order_acquire);
            for (;;)
            {
                node->m_next = currentTop;
                if (m_top.compare_exchange_weak(currentTop, node, std::memory_order_acq_rel, std::memory_order_acquire))
                    break;
            }
        }

        //! @brief Take all nodes from the queue.
        //!
        //! @return The linked list of the nodes in the reverse order of their addition or nullptr if the queue is empty.
        [[nodiscard]] Node* DequeueAll()
        {
            return m_top.exchange(nullptr, std::memory_order_acquire);
        }

        //! @brief Check if the queue is empty. The result can be outdated by the time the function returns.
        [[nodiscard]] bool Empty() const
        {
            return !m_top.load(std::memory_order_acquire);
        }

    private:
        std::atomic<Node*> m_top = nullptr;
    };
} // namespace FE
