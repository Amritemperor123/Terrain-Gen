// ----------------------------------------------------------------------------
// Legacy Single Unit Cube Class (kept for backward compatibility)
// ----------------------------------------------------------------------------
class Cube
{
public:
    Cube() = default;

    ~Cube()
    {
        releaseGpu();
    }

    void uploadToGpu()
    {
        if (VAO != 0)
            return;

        const float vertices[] =
        {
            -0.5f, -0.5f,  0.5f,     0.f, 0.f, 1.f,     0.8f, 0.8f, 0.8f,
             0.5f, -0.5f,  0.5f,     0.f, 0.f, 1.f,     0.8f, 0.8f, 0.8f,
             0.5f,  0.5f,  0.5f,     0.f, 0.f, 1.f,     0.8f, 0.8f, 0.8f,
            -0.5f,  0.5f,  0.5f,     0.f, 0.f, 1.f,     0.8f, 0.8f, 0.8f,

            -0.5f, -0.5f, -0.5f,     0.f, 0.f,-1.f,     0.8f, 0.8f, 0.8f,
             0.5f, -0.5f, -0.5f,     0.f, 0.f,-1.f,     0.8f, 0.8f, 0.8f,
             0.5f,  0.5f, -0.5f,     0.f, 0.f,-1.f,     0.8f, 0.8f, 0.8f,
            -0.5f,  0.5f, -0.5f,     0.f, 0.f,-1.f,     0.8f, 0.8f, 0.8f,

            -0.5f, -0.5f, -0.5f,    -1.f, 0.f, 0.f,     0.8f, 0.8f, 0.8f,
            -0.5f, -0.5f,  0.5f,    -1.f, 0.f, 0.f,     0.8f, 0.8f, 0.8f,
            -0.5f,  0.5f,  0.5f,    -1.f, 0.f, 0.f,     0.8f, 0.8f, 0.8f,
            -0.5f,  0.5f, -0.5f,    -1.f, 0.f, 0.f,     0.8f, 0.8f, 0.8f,

             0.5f, -0.5f,  0.5f,     1.f, 0.f, 0.f,     0.8f, 0.8f, 0.8f,
             0.5f, -0.5f, -0.5f,     1.f, 0.f, 0.f,     0.8f, 0.8f, 0.8f,
             0.5f,  0.5f, -0.5f,     1.f, 0.f, 0.f,     0.8f, 0.8f, 0.8f,
             0.5f,  0.5f,  0.5f,     1.f, 0.f, 0.f,     0.8f, 0.8f, 0.8f,

            -0.5f,  0.5f,  0.5f,     0.f, 1.f, 0.f,     0.8f, 0.8f, 0.8f,
             0.5f,  0.5f,  0.5f,     0.f, 1.f, 0.f,     0.8f, 0.8f, 0.8f,
             0.5f,  0.5f, -0.5f,     0.f, 1.f, 0.f,     0.8f, 0.8f, 0.8f,
            -0.5f,  0.5f, -0.5f,     0.f, 1.f, 0.f,     0.8f, 0.8f, 0.8f,

            -0.5f, -0.5f, -0.5f,     0.f,-1.f, 0.f,     0.8f, 0.8f, 0.8f,
             0.5f, -0.5f, -0.5f,     0.f,-1.f, 0.f,     0.8f, 0.8f, 0.8f,
             0.5f, -0.5f,  0.5f,     0.f,-1.f, 0.f,     0.8f, 0.8f, 0.8f,
            -0.5f, -0.5f,  0.5f,     0.f,-1.f, 0.f,     0.8f, 0.8f, 0.8f
        };

        const GLuint indices[] =
        {
            0, 1, 2,  2, 3, 0,
            4, 6, 5,  6, 4, 7,
            8, 9, 10, 10, 11, 8,
            12, 13, 14, 14, 15, 12,
            16, 17, 18, 18, 19, 16,
            20, 21, 22, 22, 23, 20
        };

        glGenVertexArrays(1, &VAO);
        glBindVertexArray(VAO);

        glGenBuffers(1, &VBO);
        glBindBuffer(GL_ARRAY_BUFFER, VBO);
        glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

        glGenBuffers(1, &EBO);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);

        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(0);

        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<void*>(6 * sizeof(float)));
        glEnableVertexAttribArray(1);

        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
        glEnableVertexAttribArray(2);

        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    void draw() const
    {
        if (VAO == 0)
            return;

        glBindVertexArray(VAO);
        glDrawElements(GL_TRIANGLES, INDEX_COUNT, GL_UNSIGNED_INT, nullptr);
        glBindVertexArray(0);
    }

    void releaseGpu()
    {
        if (EBO != 0)
        {
            glDeleteBuffers(1, &EBO);
            EBO = 0;
        }

        if (VBO != 0)
        {
            glDeleteBuffers(1, &VBO);
            VBO = 0;
        }

        if (VAO != 0)
        {
            glDeleteVertexArrays(1, &VAO);
            VAO = 0;
        }
    }

    GLuint getVAO() const
    {
        return VAO;
    }

    static constexpr GLsizei getIndexCount()
    {
        return INDEX_COUNT;
    }

private:
    GLuint VAO = 0;
    GLuint VBO = 0;
    GLuint EBO = 0;
    static constexpr GLsizei INDEX_COUNT = 36;
};
