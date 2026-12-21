import setuptools, sys, os
from shutil import copyfile, copytree, rmtree
from setuptools.command.build_ext import build_ext
import subprocess
from distutils.core import Extension

this_directory = os.path.abspath(os.path.dirname(__file__))
with open(os.path.join(this_directory, "README.md"), encoding="utf-8") as f:
    long_description = f.read()
Version = "3.0.0"

Plat = sys.platform

print(Plat)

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
    entry_points={
        "pyinstaller40": [
            "hook-dirs = sr_vulkan:get_hook_dirs"
        ]
    },
    python_requires = ">=3.6",
    include_package_data=True,
)
# python setup2.py bdist_wheel --plat-name=win-amd64 --python-tag=cp36.cp37.cp38.cp39.cp310.cp311.cp312.cp313
# python3 setup2.py bdist_wheel --plat-name=manylinux_2_31_aarch64 --python-tag=cp39
# python3 setup2.py bdist_wheel --plat-name=macosx_10_9_universal2 --python-tag=cp36.cp37.cp38.cp39.cp310.cp311.cp312.cp313