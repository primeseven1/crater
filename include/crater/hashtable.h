#pragma once

#include <crater/list.h>

#define FNV1A64_PRIME 0x00000100000001b3ull
#define FNV1A64_OFFSET 0xcbf29ce484222325ull

static inline u64 fnv1a64_hash(const void* bytes, size_t size) {
	const u8* b = bytes;
	u64 hash = FNV1A64_OFFSET;
	while (size--) {
		hash ^= *b++;
		hash *= FNV1A64_PRIME;
	}
	return hash;
}

struct hashtable_node {
	void* key;
	size_t key_size;
	void* value;
	unsigned int bucket; /* Index of the bucket this node lives in */
	struct list_node link;
};

struct hashtable {
	struct list_head* buckets;
	unsigned int bucket_count;
	size_t size;
	size_t value_size;
};

/**
 * @brief Create a general-purpose hashtable
 *
 * The structure of the hashtable does not care about types, and in order to avoid
 * collisions, it uses separate chaining. Since this implementation does implement rehashing,
 * it's important that you balance the head count and memory usage.
 *
 * @param bucket_count The number of buckets, the higher the number, the less collisions
 * @param value_size The size of the values
 *
 * @return A pointer to the new hashtable, NULL if memory could not be allocated
 */
struct hashtable* hashtable_create(unsigned int bucket_count, size_t value_size);

/**
 * @brief Insert a value into a hash table
 *
 * If the key already exists in the hashtable, this function will replace
 * the value there.
 *
 * The caller must hold the lock protecting the table.
 *
 * @param table The hashtable to use
 * @param key The key to use. This is copied over
 * @param value The value to use, this is also copied over
 *
 * @retval 0 Successful
 * @retval -ENOMEM Cannot allocate memory for new value
 */
int hashtable_insert(struct hashtable* table, const void* key, size_t key_size, const void* value);

/**
 * @brief Search for a value in a hash table
 *
 * The caller must hold the lock protecting the table.
 *
 * @param[in] table The table to search in
 * @param[in] key The key to use
 * @param[in] key_size The size of the key
 * @param[out] value The pointer to where the value will be copied
 *
 * @retval 0 Successful
 * @retval -ENOENT Key not found
 */
int hashtable_search(struct hashtable* table, const void* key, size_t key_size, void* value);

/**
 * @brief Remove a node from a hashtable
 *
 * Meant to be used with hashtable_for_each_entry_safe(). After calling this
 * function, the node is freed and must not be touched again.
 *
 * The caller must hold the lock protecting the table.
 *
 * @param table The table to remove from
 * @param node The node to remove
 */
void hashtable_remove_node(struct hashtable* table, struct hashtable_node* node);

/**
 * @brief Remove a value from a hashtable
 *
 * The caller must hold the lock protecting the table.
 *
 * @param table The table to remove the value from
 * @param key The key to use
 *
 * @retval 0 Successful
 * @retval -ENOENT Key not found
 */
int hashtable_remove(struct hashtable* table, const void* key, size_t key_size);

/**
 * @brief Destroy a hashtable
 *
 * This function will free everything that's related
 * to the hash table. Nothing else may be using the table.
 *
 * @param table The table to destroy
 */
void hashtable_destroy(struct hashtable* table);

/**
 * @brief Check if a hashtable is empty
 *
 * The caller must hold the lock protecting the table.
 *
 * @param table The table to check
 * @return true if the hashtable is empty, otherwise false
 */
static inline bool hashtable_empty(const struct hashtable* table) {
	return table->size == 0;
}

/**
 * @brief Get the first node in a bucket at or after a given bucket index
 *
 * Mainly an iterator helper.
 *
 * @param table The table
 * @param bucket The bucket index to start looking from
 * @return The node, or NULL if there are no nodes in the remaining buckets
 */
static inline struct hashtable_node* __hashtable_first_from(const struct hashtable* table, unsigned int bucket) {
	for (; bucket < table->bucket_count; bucket++) {
		const struct list_head* head = &table->buckets[bucket];
		if (!list_empty(head))
			return list_first_entry(head, struct hashtable_node, link);
	}
	return NULL;
}

/**
 * @brief Get the first node in a hashtable
 * @param table The table
 * @return The first node, or NULL if the table is empty
 */
static inline struct hashtable_node* hashtable_first_entry(const struct hashtable* table) {
	return __hashtable_first_from(table, 0);
}

/**
 * @brief Get the node after another node in a hashtable
 * @param table The table
 * @param node The current node
 * @return The next node, or NULL if this was the last node
 */
static inline struct hashtable_node* hashtable_next_entry(const struct hashtable* table, const struct hashtable_node* node) {
	if (!list_is_last(&table->buckets[node->bucket], &node->link))
		return list_entry(node->link.next, struct hashtable_node, link);
	return __hashtable_first_from(table, node->bucket + 1);
}

#define hashtable_for_each_entry(pos, table) \
	for ((pos) = hashtable_first_entry(table); (pos); (pos) = hashtable_next_entry(table, pos))
#define hashtable_for_each_entry_safe(pos, n, table) \
	for ((pos) = hashtable_first_entry(table), (n) = (pos) ? hashtable_next_entry(table, pos) : NULL; \
			(pos); \
			(pos) = (n), (n) = (pos) ? hashtable_next_entry(table, pos) : NULL)
