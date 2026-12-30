import setuptools, sys, os, shutil
from setuptools import Extension
from setuptools.command.build_ext import build_ext
import platform
import logging
import pathlib
logging.basicConfig(level=logging.DEBUG)

IsMacosBuildUniversal2 = False

this_directory = os.path.abspath(os.path.dirname(__file__))
readme_path = os.path.join(this_directory, "README.md")
if os.path.exists(readme_path):
    with open(readme_path, encoding="utf-8") as f:
        long_description = f.read()
else:
    long_description = ""
Version = "3.3.0"

Plat = sys.platform

print(Plat)

class CMakeExtension(Extension):
    def __init__(self, name, py_limited_api=True):
        super().__init__(name, sources=[], py_limited_api=py_limited_api)
        
        
class BuildExt(build_ext):
    def build_extension(self, ext):
        if isinstance(ext, CMakeExtension):
            self.build_cmake(ext)
        else:
            super().build_extension(ext)

    def build_cmake(self, ext):
        cwd = pathlib.Path().absolute()

        build_temp = f"{pathlib.Path(self.build_temp)}/{ext.name}"
        os.makedirs(build_temp, exist_ok=True)
        extdir = pathlib.Path(self.get_ext_fullpath(ext.name)).parent.absolute()
        out_dir = extdir / "sr_vulkan"
        out_dir.mkdir(parents=True, exist_ok=True)
        all_build_args = []
        
        if Plat == "darwin" and ("arm64" in platform.machine() or IsMacosBuildUniversal2):
                all_build_args += [
                    "-DCMAKE_SYSTEM_PROCESSOR=arm64",
                    "-DCMAKE_OSX_ARCHITECTURES=arm64",
                    "-DFLAG_-mno-sse2=OFF"
                ] 
                
        config = "Debug" if self.debug else "Release"
        out_dir_str = str(out_dir)
        print("out_file, {}".format(out_dir_str))
        cmake_args = [
            "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=" + out_dir_str,
            "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE=" + out_dir_str,
            "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=" + out_dir_str,
            "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY_RELEASE=" + out_dir_str,
            "-DCMAKE_BUILD_TYPE=" + config,
        ]
        if Plat == "darwin":
            cmake_args += [
                "-DUSE_STATIC_MOLTENVK=ON",
                "-DOpenMP_C_FLAGS=-Xclang -fopenmp",
                "-DOpenMP_CXX_FLAGS=-Xclang -fopenmp",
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
            machine = platform.machine().lower()
            if machine in ("aarch64", "arm64"):
                vulkan_lib = os.path.abspath("VulkanSDK/linux/libvulkan.aarch64.so")
            else:
                vulkan_lib = os.path.abspath("VulkanSDK/linux/libvulkan.so")
            if not os.environ.get("CC") and not os.environ.get("CXX"):
                if shutil.which("clang") and shutil.which("clang++"):
                    cmake_args += [
                        "-DCMAKE_C_COMPILER=clang",
                        "-DCMAKE_CXX_COMPILER=clang++",
                    ]
            cmake_args += [
                "-DVulkan_LIBRARY={}".format(vulkan_lib),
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
    author="tonquer, mengnitj",
    license="BSD-3-Clause",
    license_files=["LICENSE", "THIRD_PARTY_NOTICES.md"],
    author_email="mengnitj@gmail.com",
    description="Cross-platform Python super-resolution library powered by ncnn & Vulkan (Waifu2x, Real-CUGAN, RealSR, Real-ESRGAN) with 16-bit image, multi-format codec, and video support.",
    long_description=long_description,
    long_description_content_type="text/markdown",
    url="https://github.com/moecodelab/sr-ncnn-vulkan",
    packages=setuptools.find_packages(),
    install_requires=[],
    classifiers=[
        "Operating System :: OS Independent",
        "Programming Language :: Python :: 3",
        "Programming Language :: Python :: 3.8",
        "Programming Language :: Python :: 3.9",
        "Programming Language :: Python :: 3.10",
        "Programming Language :: Python :: 3.11",
        "Programming Language :: Python :: 3.12",
        "Programming Language :: Python :: 3.13",
        "Programming Language :: Python :: 3.14",
        "Programming Language :: Python :: 3.15",
        "Programming Language :: Python :: 3.16",
        "License :: OSI Approved :: BSD License",
    ],
    python_requires=">=3.8",
    include_package_data=True,
    entry_points={
        "pyinstaller40": [
            "hook-dirs = sr_vulkan:get_hook_dirs"
        ]
    },
    cmdclass={"build_ext": BuildExt},
    ext_modules=[extModule],
    options={"bdist_wheel": {"py_limited_api": "cp38"}},
)

# python setup.py sdist
