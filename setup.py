import setuptools, sys, os
from shutil import copyfile, copytree, rmtree
from setuptools.command.build_ext import build_ext
import subprocess
from distutils.core import Extension
import platform
import logging
import pathlib
logging.basicConfig(level=logging.DEBUG)

IsMacosBuildUniversal2 = False

this_directory = os.path.abspath(os.path.dirname(__file__))
with open(os.path.join(this_directory, "README.md"), encoding="utf-8") as f:
    long_description = f.read()
Version = "3.1.0"

Plat = sys.platform

print(Plat)

class CMakeExtension(Extension):
    def __init__(self, name):
        super().__init__(name, sources=[])
        
        
class BuildExt(build_ext):
    def run(self):
        for ext in self.extensions:
            if isinstance(ext, CMakeExtension):
                self.build_cmake(ext)
        super().run()

    def build_cmake(self, ext):
        cwd = pathlib.Path().absolute()

        build_temp = f"{pathlib.Path(self.build_temp)}/{ext.name}"
        os.makedirs(build_temp, exist_ok=True)
        extdir = pathlib.Path(self.get_ext_fullpath(ext.name))
        extdir.mkdir(parents=True, exist_ok=True)
        all_build_args = []
        
        if Plat == "darwin" and ("arm64" in platform.machine() or IsMacosBuildUniversal2):
                all_build_args += [
                    "-DCMAKE_SYSTEM_PROCESSOR=arm64",
                    "-DCMAKE_OSX_ARCHITECTURES=arm64",
                    "-DFLAG_-mno-sse2=OFF"
                ] 
                
        config = "Debug" if self.debug else "Release"
        print("out_file, {}".format(str(extdir.parent.absolute()) + "/sr_vulkan/"))
        cmake_args = [
            "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=" + str(extdir.parent.absolute()) + "/sr_vulkan/",
            "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE=" + str(extdir.parent.absolute()) + "/sr_vulkan/",
            "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=" + str(extdir.parent.absolute()) + "/sr_vulkan/",
            "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY_RELEASE="+ str(extdir.parent.absolute()) + "/sr_vulkan/",
            "-DCMAKE_BUILD_TYPE=" + config,
        ]
        if Plat == "darwin":
            cmake_args += [
                "-DOpenMP_C_FLAGS=\"-Xclang -fopenmp\"",
                "-DOpenMP_CXX_FLAGS=\"-Xclang -fopenmp\"",
                "-DOpenMP_C_LIB_NAMES=libomp",
                "-DOpenMP_CXX_LIB_NAMES=libomp",
                "-DCMAKE_SKIP_RPATH=TRUE" ,
                "-DCMAKE_SKIP_BUILD_RPATH=TRUE",
                "-DOpenMP_libomp_LIBRARY={}".format(os.path.abspath("VulkanSDK/macos/libomp.a")),
                "-DVulkan_LIBRARY={}".format(os.path.abspath("VulkanSDK/macos/libMoltenVK.a")),
                "-DVulkan_INCLUDE_DIR={}".format(os.path.abspath("VulkanSDK/macos/include")),
            ] + all_build_args
        elif Plat in ["win32", "win64"]:
            cmake_args += [
                "-DVulkan_LIBRARY={}".format(os.path.abspath("VulkanSDK/windows/vulkan-1.lib")),
                "-DVulkan_INCLUDE_DIR={}".format(os.path.abspath("VulkanSDK/Include")),
            ]
        else:
            cmake_args += [
                "-DCMAKE_C_COMPILER=clang",
                "-DCMAKE_CXX_COMPILER=clang++",
                "-DVulkan_LIBRARY={}".format(os.path.abspath("VulkanSDK/linux/libvulkan.so")),
                "-DVulkan_INCLUDE_DIR={}".format(os.path.abspath("VulkanSDK/Include")),
            ]
            
        build_args = [
            "--config", config
        ]

        os.chdir(build_temp)
        self.spawn(["cmake", f"{str(cwd)}/{ext.name}"] + cmake_args)
        if not self.dry_run:
            self.spawn(["cmake", "--build", "."] + build_args)
        print(build_temp)
        os.chdir(str(cwd))
        
extModule = CMakeExtension("src")
setuptools.setup(
    name="sr-vulkan",
    version=Version,
    author="tonquer",
    license="MIT",
    author_email="tonquer@qq.com",
    description="Cross-platform Python super-resolution library powered by ncnn & Vulkan (Waifu2x, Real-CUGAN, RealSR, Real-ESRGAN) with 16-bit image, multi-format codec, and video support.",
    long_description=long_description,
    long_description_content_type="text/markdown",
    url="https://github.com/moecodelab/sr-ncnn-vulkan",
    packages=setuptools.find_packages(),
    install_requires=[],
    classifiers=[
        "Operating System :: OS Independent",
        "Programming Language :: Python :: 3",
        'Programming Language :: Python :: 3.6',
        'Programming Language :: Python :: 3.7',
        'Programming Language :: Python :: 3.8',
        'Programming Language :: Python :: 3.9',
        'Programming Language :: Python :: 3.10',
        'Programming Language :: Python :: 3.11',
        'Programming Language :: Python :: 3.12',
        "License :: OSI Approved :: MIT License",
    ],
    python_requires = ">=3.6",
    include_package_data=True,
    entry_points={
        "pyinstaller40": [
            "hook-dirs = sr_vulkan:get_hook_dirs"
        ]
    },
    cmdclass={"build_ext": BuildExt},
    ext_modules=[extModule],
)

# python setup.py sdist
