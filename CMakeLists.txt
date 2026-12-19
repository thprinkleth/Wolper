cmake_minimum_required(VERSION 3.25)

project(Wolper VERSION "5.0.0" LANGUAGES C CXX)
if(WIN32)
    enable_language(RC)
endif()

# The runtime discovers the products and owns WOLPER_PRODUCT.
add_subdirectory(runtime)
