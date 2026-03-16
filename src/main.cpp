#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <stdexcept>

// OpenCV for image and video processing
#include <opencv2/opencv.hpp>
#include <opencv2/videoio.hpp>

// OpenSSL for AES encryption/decryption
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/err.h>
#include <openssl/sha.h>

// ========== HELPER & UTILITY FUNCTIONS ==========

// Helper function to handle OpenSSL errors
void handleOpenSSLErrors() {
    throw std::runtime_error("OpenSSL Error: " + std::string(ERR_error_string(ERR_get_error(), nullptr)));
}

// Check if file has a video extension
bool isVideoFile(const std::string& path) {
    std::string ext = path.substr(path.find_last_of(".") + 1);
    return ext == "avi" || ext == "mp4" || ext == "mov"; // Input can be common formats
}

// Check if file has an image extension
bool isImageFile(const std::string& path) {
    std::string ext = path.substr(path.find_last_of(".") + 1);
    return ext == "png" || ext == "bmp";
}

// ========== ENCRYPTION / DECRYPTION LOGIC ==========

std::vector<unsigned char> encrypt(const std::vector<unsigned char>& plaintext, const std::string& password) {
    unsigned char key[32], iv[16];
    if (!PKCS5_PBKDF2_HMAC(password.c_str(), password.length(), nullptr, 0, 10000, EVP_sha256(), 32, key)) handleOpenSSLErrors();
    if (!RAND_bytes(iv, sizeof(iv))) handleOpenSSLErrors();

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) handleOpenSSLErrors();

    std::vector<unsigned char> ciphertext;
    int len;
    
    if (1 != EVP_EncryptInit_ex(ctx, EVP_aes_256_cbc(), nullptr, key, iv)) handleOpenSSLErrors();
    
    ciphertext.resize(plaintext.size() + EVP_CIPHER_CTX_block_size(ctx));
    if (1 != EVP_EncryptUpdate(ctx, ciphertext.data(), &len, plaintext.data(), plaintext.size())) handleOpenSSLErrors();
    int ciphertext_len = len;

    if (1 != EVP_EncryptFinal_ex(ctx, ciphertext.data() + len, &len)) handleOpenSSLErrors();
    ciphertext_len += len;
    ciphertext.resize(ciphertext_len);

    EVP_CIPHER_CTX_free(ctx);

    std::vector<unsigned char> result(sizeof(iv));
    std::copy(std::begin(iv), std::end(iv), std::begin(result));
    result.insert(result.end(), ciphertext.begin(), ciphertext.end());

    return result;
}

std::vector<unsigned char> decrypt(const std::vector<unsigned char>& cipher_data, const std::string& password) {
    if (cipher_data.size() < 17) throw std::runtime_error("Invalid cipher data size for decryption.");
    
    unsigned char key[32];
    unsigned char iv[16];
    std::copy(cipher_data.begin(), cipher_data.begin() + 16, iv);

    if (!PKCS5_PBKDF2_HMAC(password.c_str(), password.length(), nullptr, 0, 10000, EVP_sha256(), 32, key)) handleOpenSSLErrors();

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) handleOpenSSLErrors();

    if (1 != EVP_DecryptInit_ex(ctx, EVP_aes_256_cbc(), nullptr, key, iv)) handleOpenSSLErrors();

    std::vector<unsigned char> plaintext(cipher_data.size());
    int len;
    int plaintext_len;
    const unsigned char* ciphertext = cipher_data.data() + 16;
    int ciphertext_len = cipher_data.size() - 16;

    if (1 != EVP_DecryptUpdate(ctx, plaintext.data(), &len, ciphertext, ciphertext_len)) handleOpenSSLErrors();
    plaintext_len = len;

    if (1 != EVP_DecryptFinal_ex(ctx, plaintext.data() + len, &len)) handleOpenSSLErrors();
    plaintext_len += len;
    plaintext.resize(plaintext_len);
    
    EVP_CIPHER_CTX_free(ctx);
    return plaintext;
}


// ========== STEGANOGRAPHY CORE LOGIC ==========

// Embeds bits into a single image frame
void embedBitsInFrame(cv::Mat& frame, const std::vector<bool>& bits, long& bit_index) {
    for (int i = 0; i < frame.rows; ++i) {
        for (int j = 0; j < frame.cols; ++j) {
            for (int c = 0; c < 3; ++c) { // B, G, R channels
                if (bit_index < bits.size()) {
                    cv::Vec3b& pixel = frame.at<cv::Vec3b>(i, j);
                    pixel[c] = (pixel[c] & 0xFE) | bits[bit_index];
                    bit_index++;
                } else {
                    return;
                }
            }
        }
    }
}

// Extracts bits from a single image frame
void extractBitsFromFrame(const cv::Mat& frame, std::vector<bool>& extracted_bits, long& bits_to_extract) {
    for (int i = 0; i < frame.rows; ++i) {
        for (int j = 0; j < frame.cols; ++j) {
            for (int c = 0; c < 3; ++c) {
                if (bits_to_extract > 0) {
                    const cv::Vec3b& pixel = frame.at<cv::Vec3b>(i, j);
                    extracted_bits.push_back(pixel[c] & 1);
                    bits_to_extract--;
                } else {
                    return;
                }
            }
        }
    }
}


// ========== MAIN HANDLERS FOR IMAGE & VIDEO ==========

// Hides data in a static image
void handleHideImage(const std::string& cover_path, const std::vector<unsigned char>& data, const std::string& output_path) {
    cv::Mat image = cv::imread(cover_path, cv::IMREAD_COLOR);
    if (image.empty()) throw std::runtime_error("Could not open cover image: " + cover_path);

    long image_capacity = image.rows * image.cols * 3;
    if ((data.size() * 8 + 32) > image_capacity) throw std::runtime_error("Cover image is not large enough.");

    std::vector<bool> bits_to_hide;
    uint32_t data_size = data.size();
    for (int i = 0; i < 32; ++i) bits_to_hide.push_back((data_size >> i) & 1);
    for (unsigned char byte : data) {
        for (int i = 0; i < 8; ++i) bits_to_hide.push_back((byte >> i) & 1);
    }

    long bit_index = 0;
    embedBitsInFrame(image, bits_to_hide, bit_index);

    if (!cv::imwrite(output_path, image)) throw std::runtime_error("Failed to save output image.");
    std::cout << "Successfully hid data in " << output_path << std::endl;
}

// Extracts data from a static image
std::vector<unsigned char> handleExtractImage(const std::string& stego_path) {
    cv::Mat image = cv::imread(stego_path, cv::IMREAD_COLOR);
    if (image.empty()) throw std::runtime_error("Could not open stego image: " + stego_path);
    
    std::vector<bool> size_bits;
    long bits_to_get = 32;
    extractBitsFromFrame(image, size_bits, bits_to_get);

    uint32_t data_size = 0;
    for(int i = 0; i < 32; ++i) {
        if (size_bits[i]) data_size |= (1 << i);
    }
    
    std::vector<bool> data_bits;
    bits_to_get = data_size * 8;
    long bit_offset_pixels = 32; // Skip bits used for size
    
    // Manually extract remaining bits
    for (int i = 0; i < image.rows && bits_to_get > 0; ++i) {
        for (int j = 0; j < image.cols && bits_to_get > 0; ++j) {
            for (int c = 0; c < 3 && bits_to_get > 0; ++c) {
                if (bit_offset_pixels > 0) {
                    bit_offset_pixels--;
                    continue;
                }
                const cv::Vec3b& pixel = image.at<cv::Vec3b>(i, j);
                data_bits.push_back(pixel[c] & 1);
                bits_to_get--;
            }
        }
    }

    std::vector<unsigned char> extracted_data(data_size);
    for (size_t i = 0; i < data_bits.size(); ++i) {
        if (data_bits[i]) {
            extracted_data[i/8] |= (1 << (i % 8));
        }
    }
    return extracted_data;
}

// Hides data in a video file
void handleHideVideo(const std::string& cover_path, const std::vector<unsigned char>& data, const std::string& output_path) {
    cv::VideoCapture cap(cover_path);
    if (!cap.isOpened()) throw std::runtime_error("Could not open cover video.");

    int frame_width = cap.get(cv::CAP_PROP_FRAME_WIDTH);
    int frame_height = cap.get(cv::CAP_PROP_FRAME_HEIGHT);
    double fps = cap.get(cv::CAP_PROP_FPS);
    long total_frames = cap.get(cv::CAP_PROP_FRAME_COUNT);
    
    long total_capacity_bits = total_frames * frame_width * frame_height * 3;
    if (data.size() * 8 + 32 > total_capacity_bits) throw std::runtime_error("Cover video is not long/large enough.");

    cv::VideoWriter video_out(output_path, cv::VideoWriter::fourcc('F', 'F', 'V', '1'), fps, cv::Size(frame_width, frame_height));
    if (!video_out.isOpened()) throw std::runtime_error("Could not create output video file. Check codec support.");

    std::vector<bool> bits_to_hide;
    uint32_t data_size = data.size();
    for (int i = 0; i < 32; ++i) bits_to_hide.push_back((data_size >> i) & 1);
    for (unsigned char byte : data) {
        for (int i = 0; i < 8; ++i) bits_to_hide.push_back((byte >> i) & 1);
    }

    cv::Mat frame;
    long bit_index = 0;
    while (cap.read(frame)) {
        if (bit_index < bits_to_hide.size()) {
            embedBitsInFrame(frame, bits_to_hide, bit_index);
        }
        video_out.write(frame);
    }

    cap.release();
    video_out.release();
    std::cout << "Successfully hid data in " << output_path << std::endl;
}

// Extracts data from a video file
std::vector<unsigned char> handleExtractVideo(const std::string& stego_path) {
    cv::VideoCapture cap(stego_path);
    if (!cap.isOpened()) throw std::runtime_error("Could not open stego video.");
    
    cv::Mat frame;
    std::vector<bool> extracted_bits;
    long bits_to_extract;

    // First, extract the 32-bit size header
    bits_to_extract = 32;
    while (cap.read(frame) && bits_to_extract > 0) {
        extractBitsFromFrame(frame, extracted_bits, bits_to_extract);
    }
    if (extracted_bits.size() < 32) throw std::runtime_error("Could not extract data size from video.");

    uint32_t data_size = 0;
    for(int i = 0; i < 32; ++i) {
        if (extracted_bits[i]) data_size |= (1 << i);
    }
    extracted_bits.clear();

    // Now, extract the data itself
    cap.set(cv::CAP_PROP_POS_FRAMES, 0); // Rewind video
    long total_bits_to_get = 32 + data_size * 8;
    bits_to_extract = total_bits_to_get;
    
    while(cap.read(frame) && bits_to_extract > 0) {
        extractBitsFromFrame(frame, extracted_bits, bits_to_extract);
    }
    cap.release();
    
    if (extracted_bits.size() < total_bits_to_get) throw std::runtime_error("Video ended before all data could be extracted.");
    
    std::vector<unsigned char> extracted_data(data_size);
    for(size_t i = 32; i < total_bits_to_get; ++i) {
        if (extracted_bits[i]) {
            extracted_data[(i - 32) / 8] |= (1 << ((i - 32) % 8));
        }
    }
    return extracted_data;
}


// ========== MAIN FUNCTION & ARGUMENT PARSING ==========

void printUsage() {
    std::cerr << "A tool for AES-256 encrypted steganography in images and videos.\n\n"
              << "Usage:\n"
              << "  To hide:   ./steganography hide <cover_media> <secret_file> <output_media> <password>\n"
              << "  To extract:./steganography extract <stego_media> <output_file> <password>\n\n"
              << "Supported Media:\n"
              << "  Cover Images (input): .png, .bmp\n"
              << "  Output Images (stego): .png (recommended), .bmp\n"
              << "  Cover Videos (input): .avi, .mp4, etc.\n"
              << "  Output Videos (stego): .avi (MUST use a lossless format)\n";
}

int main(int argc, char** argv) {
    if (argc < 2) {
        printUsage();
        return 1;
    }

    std::string mode = argv[1];

    try {
        if (mode == "hide" && argc == 6) {
            std::string cover_path = argv[2];
            std::string secret_path = argv[3];
            std::string output_path = argv[4];
            std::string password = argv[5];

            std::ifstream secret_file(secret_path, std::ios::binary);
            if (!secret_file) throw std::runtime_error("Could not open secret file: " + secret_path);
            std::vector<unsigned char> secret_data((std::istreambuf_iterator<char>(secret_file)), std::istreambuf_iterator<char>());

            std::cout << "Encrypting data..." << std::endl;
            std::vector<unsigned char> encrypted_data = encrypt(secret_data, password);

            if (isImageFile(cover_path)) {
                handleHideImage(cover_path, encrypted_data, output_path);
            } else if (isVideoFile(cover_path)) {
                handleHideVideo(cover_path, encrypted_data, output_path);
            } else {
                throw std::runtime_error("Unsupported cover file format. Use PNG/BMP for images or AVI/MP4 for videos.");
            }

        } else if (mode == "extract" && argc == 5) {
            std::string stego_path = argv[2];
            std::string output_path = argv[3];
            std::string password = argv[4];
            
            std::vector<unsigned char> encrypted_data;
            if (isImageFile(stego_path)) {
                encrypted_data = handleExtractImage(stego_path);
            } else if (isVideoFile(stego_path)) {
                encrypted_data = handleExtractVideo(stego_path);
            } else {
                throw std::runtime_error("Unsupported stego file format. Use PNG/BMP or AVI.");
            }

            std::cout << "Decrypting data..." << std::endl;
            std::vector<unsigned char> decrypted_data = decrypt(encrypted_data, password);
            
            std::ofstream output_file(output_path, std::ios::binary);
            if (!output_file) throw std::runtime_error("Could not open output file for writing: " + output_path);
            output_file.write(reinterpret_cast<const char*>(decrypted_data.data()), decrypted_data.size());

            std::cout << "Successfully extracted secret data to " << output_path << std::endl;

        } else {
            printUsage();
            return 1;
        }
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << std::endl;
        return 1;
    }

    return 0;
}