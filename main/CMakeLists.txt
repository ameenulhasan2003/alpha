idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES bt nvs_flash driver joltwallet__littlefs
)

littlefs_create_partition_image(littlefs ../littlefs FLASH_IN_PROJECT)
