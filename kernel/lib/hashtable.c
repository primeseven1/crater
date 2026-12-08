#include <crater/common.h>
#include <crater/hashtable.h>
#include <crater/slab.h>
#include <crater/string.h>

struct hashtable* hashtable_create(unsigned int bucket_count, size_t value_size) {
	if (bucket_count == 0 || value_size == 0)
		return NULL;
	struct hashtable* table = kmalloc(sizeof(*table), MM_ZONE_NORMAL);
	if (!table)
		return NULL;

	table->buckets = kmalloc(bucket_count * sizeof(*table->buckets), MM_ZONE_NORMAL);
	if (!table->buckets) {
		kfree(table);
		return NULL;
	}

	for (unsigned int i = 0; i < bucket_count; i++)
		list_head_init(&table->buckets[i]);

	table->bucket_count = bucket_count;
	table->size = 0;
	table->value_size = value_size;

	return table;
}

static struct hashtable_node* hashtable_node_create(const void* key, const void* value, size_t key_size, size_t value_size, unsigned int bucket) {
	struct hashtable_node* node = kmalloc(sizeof(struct hashtable_node), MM_ZONE_NORMAL);
	if (!node)
		return NULL;

	node->key = kmalloc(key_size, MM_ZONE_NORMAL);
	if (!node->key) {
		kfree(node);
		return NULL;
	}
	node->key_size = key_size;

	node->value = kmalloc(value_size, MM_ZONE_NORMAL);
	if (!node->value) {
		kfree(node->key);
		kfree(node);
		return NULL;
	}

	memcpy(node->key, key, key_size);
	memcpy(node->value, value, value_size);
	node->bucket = bucket;
	list_node_init(&node->link);

	return node;
}

int hashtable_insert(struct hashtable* table, const void* key, size_t key_size, const void* value) {
	u64 hash = fnv1a64_hash(key, key_size);
	unsigned int index = hash % table->bucket_count;
	struct list_head* bucket = &table->buckets[index];

	/* Check if the key is already in the table */
	struct hashtable_node* node;
	list_for_each_entry(node, bucket, link) {
		if (key_size == node->key_size && memcmp(node->key, key, key_size) == 0) {
			memcpy(node->value, value, table->value_size);
			return 0;
		}
	}

	/* Since there is no matching key, another node needs to be created */
	node = hashtable_node_create(key, value, key_size, table->value_size, index);
	if (!node)
		return -ENOMEM;

	list_add(bucket, &node->link);
	table->size++;
	return 0;
}

int hashtable_search(struct hashtable* table, const void* key, size_t key_size, void* value) {
	u64 hash = fnv1a64_hash(key, key_size);
	struct list_head* bucket = &table->buckets[hash % table->bucket_count];

	struct hashtable_node* node;
	list_for_each_entry(node, bucket, link) {
		if (key_size == node->key_size && memcmp(node->key, key, key_size) == 0) {
			memcpy(value, node->value, table->value_size);
			return 0;
		}
	}

	return -ENOENT;
}

void hashtable_remove_node(struct hashtable* table, struct hashtable_node* node) {
	list_remove(&node->link);
	kfree(node->key);
	kfree(node->value);
	kfree(node);
	table->size--;
}

int hashtable_remove(struct hashtable* table, const void* key, size_t key_size) {
	u64 hash = fnv1a64_hash(key, key_size);
	struct list_head* bucket = &table->buckets[hash % table->bucket_count];

	struct hashtable_node* node;
	list_for_each_entry(node, bucket, link) {
		if (key_size == node->key_size && memcmp(node->key, key, key_size) == 0) {
			hashtable_remove_node(table, node);
			return 0;
		}
	}

	return -ENOENT;
}

void hashtable_destroy(struct hashtable* table) {
	struct hashtable_node* pos, *tmp;
	hashtable_for_each_entry_safe(pos, tmp, table)
		hashtable_remove_node(table, pos);

	kfree(table->buckets);
	kfree(table);
}
